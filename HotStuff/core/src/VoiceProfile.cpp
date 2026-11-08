#include "hotstuff/VoiceProfile.h"
#include "hotstuff/Phonemes.h"
#include <fstream>
#include <sstream>

namespace hotstuff {

std::shared_ptr<const VoiceProfile> loadVoiceProfile(const std::string& path, std::string* err) {
    std::ifstream f(path);
    if (!f) { if (err) *err = "cannot open " + path; return nullptr; }
    auto v = std::make_shared<VoiceProfile>();
    std::string line;
    bool hasBody = false;
    while (std::getline(f, line)) {
        std::istringstream s(line);
        std::string cmd; s >> cmd;
        if (cmd.empty() || cmd[0] == '#') continue;
        if (cmd == "voice") s >> v->name;
        else if (cmd == "body") {
            std::string key; float val;
            while (s >> key >> val) {
                if (key == "length") v->body.lengthCm = val;
                else if (key == "pharynx") v->body.pharynxFraction = val;
                else if (key == "mouth") v->body.mouthWidth = val;
                else if (key == "palate") v->body.palateHeight = val;
                else if (key == "tongue") v->body.tongueSize = val;
                else if (key == "lips") v->body.lipWidth = val;
            }
            hasBody = true;
        } else if (cmd == "larynx") {
            std::string key; float val;
            while (s >> key >> val) {
                if (key == "rest") v->larynx.rest = val;
                else if (key == "swing") v->larynx.swing = val;
                else if (key == "soft") v->larynx.soft = val;
                else if (key == "gap") v->larynx.gap = val;
                else if (key == "low") v->larynx.low = val;
            }
        } else if (cmd == "pose") {
            std::string sym; s >> sym;
            const int idx = phonemeIndex(sym);
            if (idx < 0) { if (err) *err = "unknown phoneme " + sym; return nullptr; }
            Pose p{};
            for (int a = 0; a < ART_COUNT; ++a) if (!(s >> p[a])) { if (err) *err = "short pose for " + sym; return nullptr; }
            v->poses[idx] = p;
        }
    }
    if (!hasBody || v->poses.empty()) { if (err) *err = "no body or poses in " + path; return nullptr; }
    return v;
}

} // namespace hotstuff
