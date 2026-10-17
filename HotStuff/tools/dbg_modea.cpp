// dbg: is the skeleton rigid? upper teeth/gums fixed, jaw bone one rigid body.
#include "../plugin/MouthAsset.h"
#include <cmath>
#include <cstdio>
using namespace hotstuff; using namespace hotstuff_ui;
static float dist(const std::vector<float>& P, size_t a, size_t b) {
    float dx = P[3*a]-P[3*b], dy = P[3*a+1]-P[3*b+1], dz = P[3*a+2]-P[3*b+2]; return std::sqrt(dx*dx+dy*dy+dz*dz);
}
int main() {
    MouthAsset m; if (!m.load("assets/mouth.hsm")) { std::printf("%s\n", m.error().c_str()); return 1; }
    for (float jaw : {0.f, 0.3f, 0.62f, 1.f}) {
        Pose p{}; p[JAW] = jaw; p[LIP_ROUND] = 0.7f; p[TB_Y] = 0.8f;      // lips and tongue busy too
        m.blend(p);
        float upMove = 0, jawErr = 0, pairErr = 0;
        const MouthPart *tb = nullptr, *gb = nullptr;
        for (auto& part : m.parts()) {
            if (part.name == "teeth_top" || part.name == "gums_top")
                for (size_t i = 0; i < part.pos.size(); ++i) upMove = std::max(upMove, std::fabs(part.pos[i] - part.rest[i]));
            if (part.name == "teeth_bottom") tb = &part;
            if (part.name == "gums_bottom") gb = &part;
        }
        // Rigid: distances between sample points inside the bone are unchanged.
        for (const MouthPart* part : {tb, gb}) {
            size_t n = part->rest.size() / 3;
            for (size_t k = 0; k < 400; ++k) { size_t a = (k * 7919) % n, b = (k * 104729 + 13) % n;
                jawErr = std::max(jawErr, std::fabs(dist(part->pos, a, b) - dist(part->rest, a, b))); }
        }
        // Teeth and gums move as ONE bone: a tooth point and a gum point keep their distance.
        for (size_t k = 0; k < 400; ++k) { size_t a = (k * 7919) % (tb->rest.size() / 3), b = (k * 104729) % (gb->rest.size() / 3);
            float dr = std::sqrt(std::pow(tb->rest[3*a]-gb->rest[3*b],2.f)+std::pow(tb->rest[3*a+1]-gb->rest[3*b+1],2.f)+std::pow(tb->rest[3*a+2]-gb->rest[3*b+2],2.f));
            float dp = std::sqrt(std::pow(tb->pos[3*a]-gb->pos[3*b],2.f)+std::pow(tb->pos[3*a+1]-gb->pos[3*b+1],2.f)+std::pow(tb->pos[3*a+2]-gb->pos[3*b+2],2.f));
            pairErr = std::max(pairErr, std::fabs(dp - dr)); }
        std::printf("jaw %.2f: upper teeth/gums moved %.4f mm | jaw bone shape error %.4f mm | teeth-vs-gums error %.4f mm\n",
                    jaw, upMove * 10, jawErr * 10, pairErr * 10);
    }
}
