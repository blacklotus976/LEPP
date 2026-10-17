// MouthView.h -- draws the physical mouth with Dear ImGui's draw list.
// Pure presentation: everything comes from the same Pose/MouthShape that
// drives the tube, so what you see is what is being simulated.
#pragma once
#include "imgui.h"
#include "hotstuff/Geometry.h"

namespace hotstuff_ui {

// Front view: red lips, white teeth, pink pointed tongue.
void drawFrontMouth(ImDrawList* dl, ImVec2 p0, ImVec2 size, const hotstuff::MouthShape& m,
                    const hotstuff::Pose& pose, float timeSec);

// Side (midsagittal) view: palate, pharynx wall, tongue, jaw, teeth, lips.
void drawSagittal(ImDrawList* dl, ImVec2 p0, ImVec2 size, const hotstuff::MouthShape& m);

// Area function: glottis (left) -> lips (right).
void drawAreaFunction(ImDrawList* dl, ImVec2 p0, ImVec2 size, const hotstuff::MouthShape& m, int sourceIndex);

} // namespace hotstuff_ui
