#include "hotstuff/Geometry.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace hotstuff {

namespace {
constexpr float PI = 3.14159265358979f;

// ── Midline of the nominal (14.5 cm) female tract ─────────────────────────
// glottis (0,0) -> straight up the pharynx -> 90 deg bend (radius 2) -> oral
// cavity straight forward to the lips. x toward the lips, y up.
constexpr float kPharynxLen = 6.5f;
constexpr float kBendR      = 2.0f;
constexpr float kBendLen    = PI * kBendR * 0.5f;          // 3.1416
constexpr float kOralStart  = kPharynxLen + kBendLen;      // 9.6416
constexpr float kLipEndX    = 2.0f + (Geometry::kNominalLength - kOralStart);  // 6.858
constexpr float kMidY       = 8.5f;                         // oral midline height

// Landmarks along the oral midline (x, nominal cm).
constexpr float kRidgeX     = 5.3f;    // alveolar ridge
constexpr float kIncisorX0  = 5.75f;   // upper incisors (lingual)
constexpr float kIncisorX1  = 6.25f;   // upper incisors (labial)
constexpr float kIncisorEdgeY = 8.45f;
constexpr Vec2  kCondyle    = {-0.5f, 9.8f};

struct Line { Vec2 c, n; };

Line midline(float s) {
    if (s <= kPharynxLen) return {{0.f, s}, {-1.f, 0.f}};
    if (s <= kOralStart) {
        float phi = PI - (s - kPharynxLen) / kBendR;
        return {{2.f + kBendR * std::cos(phi), kPharynxLen + kBendR * std::sin(phi)},
                {std::cos(phi), std::sin(phi)}};
    }
    return {{2.f + (s - kOralStart), kMidY}, {0.f, 1.f}};
}

Vec2 rot(Vec2 p, Vec2 c, float th) {           // clockwise rotation about c
    float rx = p.x - c.x, ry = p.y - c.y, cs = std::cos(th), sn = std::sin(th);
    return {c.x + rx * cs + ry * sn, c.y - rx * sn + ry * cs};
}

float cross(Vec2 o, Vec2 a, Vec2 b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

// Andrew's monotone chain, CCW. Sorts p in place, writes h (no allocation
// once the scratch vectors have grown -- this runs on the audio thread).
void hull(std::vector<Vec2>& p, std::vector<Vec2>& h) {
    std::sort(p.begin(), p.end(), [](Vec2 a, Vec2 b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
    if (p.size() < 3) { h = p; return; }
    h.resize(2 * p.size());
    size_t k = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) --k;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0) --k;
        h[k++] = p[i - 1];
    }
    h.resize(k - 1);
}

// Interval of t where c + t n lies inside the convex CCW polygon (Cyrus-Beck).
bool clipConvex(const std::vector<Vec2>& poly, Vec2 c, Vec2 n, float& t0, float& t1) {
    t0 = -1e9f; t1 = 1e9f;
    const size_t m = poly.size();
    if (m < 3) return false;
    for (size_t i = 0; i < m; ++i) {
        Vec2 a = poly[i], b = poly[(i + 1) % m];
        // inside (CCW): cross(b-a, p-a) >= 0
        float ex = b.x - a.x, ey = b.y - a.y;
        float num = ex * (c.y - a.y) - ey * (c.x - a.x);   // value at t=0
        float den = ex * n.y - ey * n.x;                   // d/dt
        if (std::fabs(den) < 1e-9f) { if (num < 0) return false; continue; }
        float t = -num / den;
        if (den > 0) t0 = std::max(t0, t); else t1 = std::min(t1, t);
        if (t0 > t1) return false;
    }
    return true;
}

float smooth01(float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3 - 2 * x); }
} // namespace

static const char* kArtNames[ART_COUNT] = {
    "jaw", "tb_x", "tb_y", "tip_up", "tip_fwd", "tip_out", "tip_lat",
    "lip_round", "lip_spread", "lip_protrude", "lip_upper", "lip_lower", "velum"};
static const float kArtMin[ART_COUNT] = {0, -1.5f, -1.5f, -1, -1, 0, -1, 0, 0, 0, -1, -1, 0};
static const float kArtMax[ART_COUNT] = {1, 1.5f, 1.5f, 1.2f, 1, 1, 1, 1, 1, 1, 1, 1, 1};

const char* artName(int a) { return (a >= 0 && a < ART_COUNT) ? kArtNames[a] : "?"; }
float artMin(int a) { return kArtMin[a]; }
float artMax(int a) { return kArtMax[a]; }
int artFromName(const char* name) {
    for (int i = 0; i < ART_COUNT; ++i) if (std::strcmp(name, kArtNames[i]) == 0) return i;
    return -1;
}

Pose applyAnatomy(const Pose& in, const Body& b, bool* hit) {
    Pose p = in;
    bool contact = false;
    for (int a = 0; a < ART_COUNT; ++a) p[a] = std::clamp(p[a], artMin(a), artMax(a));
    const float out = p[TIP_OUT];
    // Lips: pucker and smile are antagonists.
    if (p[LIP_ROUND] + p[LIP_SPREAD] > 1.f) { float k = 1.f / (p[LIP_ROUND] + p[LIP_SPREAD]); p[LIP_ROUND] *= k; p[LIP_SPREAD] *= k; }
    if (out > 0.f) {
        // The tongue (~1.1 cm thick at the incisors) sits between the teeth:
        // the incisors open ~2.1 cm per unit JAW (measured on the 3D body), so
        // a fully protruded tongue needs JAW >= ~0.6 or the teeth crush it.
        p[JAW] = std::max(p[JAW], 0.6f * out + 0.35f * std::fabs(p[TIP_UP]) * out);
        // The lips cannot close or pucker tight around it; the lower lip rolls down.
        p[LIP_LOWER] = std::min(p[LIP_LOWER], 0.1f - 0.5f * out);
        p[LIP_ROUND] = std::min(p[LIP_ROUND], 1.f - 0.55f * out);
        // Up/down flapping needs vertical room: the lips go toward an O.
        p[LIP_ROUND] = std::max(p[LIP_ROUND], 0.45f * std::fabs(p[TIP_UP]) * out);
        p[LIP_SPREAD] = std::min(p[LIP_SPREAD], 1.f - p[LIP_ROUND]);
        // Sideways: the tip must stay inside the lip opening. Half-width of the
        // opening (cm) vs. the tongue's half-width (~1.0 cm) + its excursion.
        auto halfOpen = [&](float spread, float round) { return 1.45f * b.lipWidth * (1.f - 0.62f * round + 0.45f * spread); };
        const float reachPerUnit = 1.1f;                   // cm of tip travel per unit TIP_LAT
        float need = 1.0f + std::fabs(p[TIP_LAT]) * reachPerUnit * out;
        if (halfOpen(p[LIP_SPREAD], p[LIP_ROUND]) < need) {
            // The lips do NOT stretch by themselves: the tongue goes as far as the
            // opening allows and presses ~2.5 mm into the corner (the contact
            // that makes "lelele"). Stretch the lips in the pose to give it room.
            float room = halfOpen(p[LIP_SPREAD], p[LIP_ROUND]) - 1.0f + 0.25f;
            float maxLat = std::max(0.f, room / (reachPerUnit * std::max(out, 1e-3f)));
            // Soft, like tissue: from 60% of the room on, the corner gives way
            // gradually (tanh knee). A hard stop flattened every swing of a
            // fast lelele into a square-ish wave -- its harmonics were heard as
            // a buzzy new tone at twice the wiggle rate.
            const float knee = 0.6f * maxLat, lat = std::fabs(p[TIP_LAT]);
            if (lat > knee) {
                const float span = std::max(maxLat - knee, 1e-4f);
                p[TIP_LAT] = std::copysign(knee + span * std::tanh((lat - knee) / span), p[TIP_LAT]);
                contact = lat > maxLat;
            }
        }
    }
    if (hit) *hit = contact;
    return p;
}

float Geometry::oralStartNominal() { return kOralStart; }

float Geometry::physToNominal(float s, const Body& b) {
    const float L = std::max(1.f, b.lengthCm), pf = std::clamp(b.pharynxFraction, 0.3f, 0.85f);
    const float u = s / L;
    return u < pf ? u / pf * kOralStart
                  : kOralStart + (u - pf) / (1.f - pf) * (kNominalLength - kOralStart);
}

float Geometry::nominalToPhys(float sn, const Body& b) {
    const float L = std::max(1.f, b.lengthCm), pf = std::clamp(b.pharynxFraction, 0.3f, 0.85f);
    const float u = sn < kOralStart ? sn / kOralStart * pf
                                    : pf + (sn - kOralStart) / (kNominalLength - kOralStart) * (1.f - pf);
    return u * L;
}

float Geometry::landmarkCm(const char* name) {
    // nominal arclength of an oral x position
    auto oralS = [](float x) { return kOralStart + (x - 2.f); };
    if (!std::strcmp(name, "lips"))    return oralS(6.55f);
    if (!std::strcmp(name, "teeth"))   return oralS(6.0f);
    if (!std::strcmp(name, "ridge"))   return oralS(kRidgeX);
    if (!std::strcmp(name, "postalv")) return oralS(4.7f);
    if (!std::strcmp(name, "palate"))  return oralS(3.6f);
    if (!std::strcmp(name, "velar"))   return kPharynxLen + kBendLen * 0.75f;
    if (!std::strcmp(name, "uvular"))  return kPharynxLen + kBendLen * 0.35f;
    if (!std::strcmp(name, "pharynx")) return 4.0f;
    if (!std::strcmp(name, "glottis")) return 0.2f;
    return -1.f;
}

void Geometry::compute(const Pose& p, const Body& b, int sections, float sectionLenCm, MouthShape& out) const {
    const float jawTh = p[JAW] * 0.24f * b.jawRange;    // up to ~14 degrees
    const float ts    = b.tongueSize;

    // ── Tongue (one convex body: root + dorsum circle + blade/tip) ─────────
    // Tongue-out pulls the body forward and down (the muscle is incompressible).
    const float out_ = p[TIP_OUT];
    Vec2 tcJaw = {2.3f + 0.95f * p[TB_X] + 0.55f * out_, 6.2f + 0.95f * p[TB_Y] - 0.75f * out_};
    const float r = 1.8f * ts;
    Vec2 tc = rot(tcJaw, kCondyle, jawTh * 0.7f);     // the tongue rides ~70% on the jaw
    Vec2 tcRest = rot({2.3f, 6.2f}, kCondyle, jawTh * 0.7f);
    Vec2 bodyShift = {tc.x - tcRest.x, tc.y - tcRest.y};

    Vec2 tipJaw = {5.45f + 0.45f * p[TIP_FWD] + 2.0f * out_, 7.95f + 1.15f * p[TIP_UP] + 0.35f * out_};
    Vec2 tip = rot(tipJaw, kCondyle, jawTh);
    // The tip is carried by the body, but rests behind the lower incisors
    // (genioglossus anchors it) unless TIP_UP lifts it.
    tip.x += 0.5f * bodyShift.x; tip.y += 0.15f * bodyShift.y;
    // The tip cannot leave the body: limit reach from the dorsum.
    {
        float dx = tip.x - tc.x, dy = tip.y - tc.y, d = std::sqrt(dx * dx + dy * dy);
        float maxReach = r + 2.0f + 2.2f * out_;
        if (d > maxReach) { tip.x = tc.x + dx * maxReach / d; tip.y = tc.y + dy * maxReach / d; }
    }

    thread_local std::vector<Vec2> tpts, tongue, floorP, lowerTeeth;
    tpts.clear();
    for (int a = -60; a <= 240; a += 10) {            // dorsum + back
        float ang = a * PI / 180.f;
        tpts.push_back({tc.x + r * std::cos(ang), tc.y + r * std::sin(ang)});
    }
    // Tongue root: pulled forward by fronting (genioglossus) -- opens the
    // pharynx for front vowels, closes it for /a/.
    Vec2 rootA = {0.6f + 0.3f * p[TB_X], 2.2f}, rootB = {2.6f, 2.2f};
    tpts.push_back(rootA); tpts.push_back(rootB);
    tpts.push_back(tip);
    tpts.push_back({tip.x - 0.25f, tip.y - 0.4f});
    tpts.push_back(rot({4.8f, 6.6f}, kCondyle, jawTh)); // floor attachment
    hull(tpts, tongue);

    // ── Jaw: floor of the mouth + lower incisors ──────────────────────────
    floorP.assign({rot({3.4f, 6.0f}, kCondyle, jawTh), rot({5.8f, 6.0f}, kCondyle, jawTh),
                   rot({5.8f, 7.35f}, kCondyle, jawTh), rot({3.4f, 7.35f}, kCondyle, jawTh)});
    std::array<Vec2, 4> lt = {rot({kIncisorX0, 6.9f}, kCondyle, jawTh), rot({6.15f, 6.9f}, kCondyle, jawTh),
                              rot({6.2f, 8.42f}, kCondyle, jawTh), rot({5.85f, 8.45f}, kCondyle, jawTh)};
    lowerTeeth.assign(lt.begin(), lt.end());

    // ── Lips ───────────────────────────────────────────────────────────────
    const float round_ = p[LIP_ROUND], spread = p[LIP_SPREAD], prot = std::max(p[LIP_PROTRUDE], 0.6f * round_);
    float yUpper = kMidY + 0.12f + 0.38f * p[LIP_UPPER] - 0.12f * round_;
    Vec2 lowerLip = rot({6.6f, 8.36f + 0.45f * p[LIP_LOWER] + 0.1f * round_}, kCondyle, jawTh);
    float lipGap = std::max(0.f, yUpper - lowerLip.y);
    float lipW = 2.9f * b.lipWidth * (1.f - 0.62f * round_ + 0.45f * spread);
    // The lips cover everything in front of the incisors (>= 0.6 cm); protrusion
    // lengthens that tube (the main way rounding lowers formants).
    float lipTubeLen = std::clamp(0.62f + 0.85f * prot, 0.62f, 1.5f);
    float lipArea = 0.78f * lipGap * lipW;
    // A tongue stuck out sits IN the lip opening and blocks part of it. The
    // opening is an oval (tall in the middle, thin at the corners), so a
    // tongue flicked toward a corner frees the tall middle: the open area --
    // and with it the sound -- pumps twice per left-right cycle.
    if (out_ > 0.f && lipGap > 0.f) {
        const float a = 0.5f * lipW;                              // half-width of the opening
        const float tw = (1.6f - 0.4f * out_) * 0.5f;             // half-width of the tongue in the opening
        const float th = 1.0f;                                     // tongue thickness at the lips (cm, protruded)
        const float d = std::fabs(p[TIP_LAT]) * 1.1f * out_;      // sideways offset of its centre
        float occ = 0.f;
        const int K = 16;                                         // integrate the blocked strip across its width
        for (int k = 0; k < K; ++k) {
            float xx = d - tw + (2.f * tw) * (k + 0.5f) / K;
            float h = std::fabs(xx) < a ? lipGap * std::sqrt(1.f - (xx / a) * (xx / a)) : 0.f;   // oval height here
            occ += std::min(th * out_, h) * (2.f * tw / K);
        }
        lipArea = std::max(0.05f, lipArea - 0.78f * occ);
        // CONTACT: at the end of a flick the tongue presses into a lip corner
        // (and up against the upper lip), sealing most of the opening for an
        // instant -- the "l" in lelele / lololo. How close the tongue's edge
        // gets to the corner decides it: relaxed lips are touched on every
        // flick, lips stretched wide leave room and are not.
        const float halfOpen = 1.45f * b.lipWidth * (1.f - 0.62f * round_ + 0.45f * spread);
        const float reach = (0.8f + std::fabs(p[TIP_LAT]) * 1.1f * out_) / std::max(halfOpen, 0.3f);
        // Relaxed lips around a protruded tongue yield: the contact narrows the
        // opening, it does not seal it. Sealing 92% at every flick gave 14
        // near-closures a second in a fast "lelele" -- a buzzy 7 Hz warble with
        // ~9 dB level swings, nothing like humming it. Now a gentle, gradual
        // narrowing (at most ~45%).
        const float side = smooth01((reach - 0.75f) / 0.35f);
        const float up = smooth01((p[TIP_UP] * out_ - 0.5f) / 0.5f);           // tip pressed to the upper lip
        lipArea *= (1.f - 0.45f * side) * (1.f - 0.5f * up);
        lipArea = std::max(0.02f, lipArea);
    }

    // ── Outer wall offset o(s) along each grid line ────────────────────────
    auto outerOffset = [&](float s, float x) -> float {
        if (s <= kPharynxLen) return 1.0f;
        if (s <= kOralStart) return 1.0f - 0.25f * p[VELUM];
        const float ph = 1.05f * b.palateHeight;
        if (x < 4.0f) return ph;
        if (x < kRidgeX) return ph + (0.55f - ph) * (x - 4.0f) / (kRidgeX - 4.0f);
        if (x < kIncisorX0) return 0.55f + (0.0f - 0.55f) * (x - kRidgeX) / (kIncisorX0 - kRidgeX);
        if (x < kIncisorX1) return kIncisorEdgeY - kMidY;
        return yUpper - kMidY;
    };

    // ── Sample the grid ─────────────────────────────────────────────────────
    out.area.assign(sections, 0.f);
    out.dist.assign(sections, 0.f);
    out.teethFrom = out.teethTo = -1;
    const float sectionLen = sectionLenCm;
    for (int i = 0; i < sections; ++i) {
        float s = physToNominal((i + 0.5f) * sectionLen, b);   // nominal arclength
        // The last section plus the tract's fractional end section are, together,
        // the lip end: sample the middle of what is left up to the lips.
        if (i == sections - 1 && sectionLen * sections < b.lengthCm)
            s = physToNominal(0.5f * ((sections - 1) * sectionLen + b.lengthCm), b);
        Line L = midline(s);
        float x = L.c.x;
        float A, d;
        if (s < 2.0f) {                                         // larynx tube (epilarynx), fixed
            A = 0.75f + 0.2f * s;
            d = A / 1.8f;
        } else if (s >= kOralStart && x >= kLipEndX - lipTubeLen) {   // lips
            A = lipArea;
            d = lipGap;
        } else {
            float o = outerOffset(s, x);
            float inner = -2.2f;
            float t0, t1;
            auto consider = [&](const std::vector<Vec2>& poly) {
                if (clipConvex(poly, L.c, L.n, t0, t1) && t1 > -3.5f && t0 < o + 0.3f)
                    inner = std::max(inner, std::min(t1, o));
            };
            consider(tongue);
            if (s >= kOralStart) { consider(floorP); consider(lowerTeeth); }
            d = std::max(0.f, o - inner);
            const float mw = b.mouthWidth;
            if (s <= kPharynxLen)                 A = 1.75f * std::pow(d, 1.35f);
            else if (x < kIncisorX0)              A = 2.0f * mw * std::pow(d, 1.5f);
            else                                  A = 2.5f * mw * d + 0.3f * b.teethGap;
            // Lateral channels beside a tongue tip wiggled sideways (/l/-like).
            if (s >= kOralStart && std::fabs(p[TIP_LAT]) > 0 && x > tip.x - 1.2f && x < tip.x + 0.2f)
                A += 0.45f * std::fabs(p[TIP_LAT]);
            // Tongue stuck out between the teeth fills the incisor gap.
            if (out_ > 0 && x >= kIncisorX0)
                A *= 1.f - 0.65f * smooth01(out_ * 1.5f);
        }
        out.area[i] = std::max(0.f, A);
        out.dist[i] = d;
        if (s >= kOralStart) {
            if (x < kIncisorX0) out.teethFrom = i;                       // last section behind the teeth
            else if (x >= kIncisorX1 && out.teethTo < 0) out.teethTo = i; // first one in front
        }
    }
    out.velumArea = 1.6f * smooth01(p[VELUM]);

    // ── Shapes for the renderer ────────────────────────────────────────────
    out.outerWall.clear();
    for (float s = 0.f; s <= kNominalLength + 1e-3f; s += 0.25f) {
        Line L = midline(s);
        float o = (s < 2.0f) ? 0.5f : outerOffset(s, L.c.x);
        out.outerWall.push_back({L.c.x + o * L.n.x, L.c.y + o * L.n.y});
    }
    out.tongue = tongue;
    out.jawFloor = floorP;
    out.lowerTeeth = lt;
    out.upperTeeth = {Vec2{kIncisorX0, 9.45f}, Vec2{kIncisorX1, 9.45f}, Vec2{6.3f, kIncisorEdgeY}, Vec2{5.9f, kIncisorEdgeY}};
    out.upperLip = {kLipEndX + 0.2f * prot, yUpper};
    out.lowerLip = {lowerLip.x + 0.2f * prot, lowerLip.y};
    out.tip = tip;
    out.tongueCenter = tc;
    out.tongueRadius = r;
    out.jawAngle = jawTh;
    out.lipGap = lipGap;
    out.lipWidthCm = lipW;
    out.upperTeethShow = lipGap > 0.02f ? std::clamp(yUpper - kIncisorEdgeY, 0.f, 1.0f) : 0.f;
    float lowerTeethTop = rot({6.0f, 8.43f}, kCondyle, jawTh).y;
    out.lowerTeethShow = lipGap > 0.02f ? std::clamp(lowerTeethTop - lowerLip.y, 0.f, 0.9f) : 0.f;
    out.tongueOut = std::clamp((tip.x - kIncisorX1) / 2.0f, 0.f, 1.f);
}

} // namespace hotstuff
