// VoiceProfile.h -- one person's mouth: anatomy plus a mouth shape per vowel.
// Fitted to that person's formants by tools/voicefit.cpp, stored as plain text.
//   voice <name>
//   body length L pharynx P mouth M palate H tongue T lips W
//   pose <PHONEME> <one number per articulator>
//   larynx rest R swing S soft F gap G low L     (optional; the folds: see Settings::foldRest)
#pragma once
#include "hotstuff/Geometry.h"
#include <map>
#include <memory>
#include <string>

namespace hotstuff {

struct VoiceProfile {
    std::string name;
    Body body{};
    std::map<int, Pose> poses;          // phoneme index -> this voice's shape
    struct Larynx { float rest = 0.01f, swing = 0.10f, soft = 0.003f, gap = 0.02f, low = 155.f; } larynx;   // a young woman's, unless the file says otherwise
    const Pose* find(int phoneme) const { auto it = poses.find(phoneme); return it == poses.end() ? nullptr : &it->second; }
};

// Null on a missing or malformed file; `err` says why.
std::shared_ptr<const VoiceProfile> loadVoiceProfile(const std::string& path, std::string* err = nullptr);

} // namespace hotstuff
