// MouthAsset.h -- the sculpted, measured mouth (assets/mouth.hsm, built by
// tools/assets/build_mouth.py from Google GNM Head + the CGTrader inner mouth).
//
// Each part has a rest shape and per-control displacement fields ("actions":
// jaw, round, spread, protrude, upper_raise, lower_drop, lower_raise, tip_out,
// tip_up, tip_lat, body_up, body_fwd). Every action is a REAL human
// deformation (projected onto GNM's measured lower-face / tongue spaces), so
// blending them keeps the mouth anatomical. Units: cm, mouth centre = origin.
#pragma once
#include <string>
#include <vector>
#include "hotstuff/Geometry.h"

namespace hotstuff_ui {

struct MouthPart {
    std::string name;
    int material = 0;                 // 0 lips/skin, 1 teeth, 2 tongue, 3 face mask (depth only), 4 inner wall, 5 gums
    std::vector<float> rest;          // xyz * n
    std::vector<float> lipness;       // 0 skin .. 1 lipstick (lips part)
    std::vector<float> edgeDist;      // cm to the nearest lipstick point at rest (lips part)
    std::vector<int> tris;            // 3 * m
    std::vector<int> actionIndex;     // which actions this part has
    std::vector<std::vector<float>> deltas;   // per stored action: xyz * n
    // Posed (output of blend()).
    std::vector<float> pos, nrm;
    bool normalsReady = false;
};

class MouthAsset {
public:
    bool load(const std::string& path);
    bool loaded() const { return !m_parts.empty(); }
    // Controls from the simulated pose (already through applyAnatomy()).
    void blend(const hotstuff::Pose& p);
    const std::vector<MouthPart>& parts() const { return m_parts; }
    const std::string& error() const { return m_error; }
private:
    std::vector<std::string> m_actions;
    std::vector<MouthPart> m_parts;
    std::string m_error;
};

} // namespace hotstuff_ui
