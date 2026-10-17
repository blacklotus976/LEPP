#include "MouthView.h"
#include <algorithm>
#include <cmath>
#include <vector>

using namespace hotstuff;

namespace hotstuff_ui {

namespace {
constexpr float PI = 3.14159265f;
ImU32 rgba(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }
ImVec2 operator+(ImVec2 a, ImVec2 b) { return {a.x + b.x, a.y + b.y}; }

// Opening of the lips as two edge functions over u in [-1,1] (corner..corner).
struct Opening {
    float cx, cy, halfW, up, down, pinch;
    float top(float u) const    { float e = std::pow(std::max(0.f, 1.f - std::pow(std::fabs(u), pinch)), 0.62f); return cy - up * e; }
    float bottom(float u) const { float e = std::pow(std::max(0.f, 1.f - std::pow(std::fabs(u), pinch)), 0.62f); return cy + down * e; }
    float x(float u) const { return cx + u * halfW; }
};
} // namespace

void drawFrontMouth(ImDrawList* dl, ImVec2 p0, ImVec2 size, const MouthShape& m, const Pose& pose, float timeSec) {
    const ImVec2 p1 = p0 + size;
    // Skin, warm light from above.
    dl->AddRectFilledMultiColor(p0, p1, rgba(246, 212, 196), rgba(246, 212, 196), rgba(222, 170, 150), rgba(222, 170, 150));
    const float s = std::min(size.x / 7.5f, size.y / 4.6f);      // px per cm
    const float cx = p0.x + size.x * 0.5f + pose[JAW] * 0.f, cy = p0.y + size.y * 0.47f;

    const float round_ = pose[LIP_ROUND], spread = pose[LIP_SPREAD];
    const float gap = std::max(0.f, m.lipGap);
    const float jawDrop = m.jawAngle * 7.f;                      // cm the chin moves
    Opening o;
    o.cx = cx + pose[JAW] * 0.f;
    o.cy = cy;
    o.halfW = 0.5f * s * std::max(1.2f, m.lipWidthCm * 0.95f);
    o.up = s * (0.38f * gap + 0.05f);
    o.down = s * (0.62f * gap + 0.05f);
    o.pinch = 1.6f + 1.6f * round_ - 0.5f * spread;               // round lips -> round hole

    // Chin / jaw shading moves with the jaw.
    dl->AddRectFilledMultiColor(ImVec2(p0.x, cy + s * (1.2f + jawDrop * 0.4f)), p1,
                                rgba(222, 170, 150, 0), rgba(222, 170, 150, 0), rgba(190, 130, 115, 160), rgba(190, 130, 115, 160));

    const int N = 48;
    std::vector<ImVec2> pts;
    auto opening = [&](std::vector<ImVec2>& out) {
        out.clear();
        for (int i = 0; i <= N; ++i) { float u = -1.f + 2.f * i / N; out.push_back({o.x(u), o.top(u)}); }
        for (int i = N; i >= 0; --i) { float u = -1.f + 2.f * i / N; out.push_back({o.x(u), o.bottom(u)}); }
    };

    if (gap > 0.01f) {
        // Mouth interior.
        opening(pts);
        dl->AddConcavePolyFilled(pts.data(), (int)pts.size(), rgba(70, 12, 24));
        // Throat glow at the back.
        dl->AddCircleFilled(ImVec2(cx, cy + o.down * 0.2f), std::min(o.halfW, o.down + o.up) * 0.45f, rgba(110, 25, 40, 120), 32);

        // Tongue inside (sits on the floor, behind the lower teeth).
        const float tongueW = o.halfW * 0.78f;
        const float tongueTop = cy + o.down * (0.55f - 0.6f * std::clamp(pose[TB_Y] * 0.5f + pose[TIP_UP] * 0.3f, -0.6f, 0.9f));
        const float lat = pose[TIP_LAT] * 0.25f * tongueW;
        std::vector<ImVec2> tg;
        for (int i = 0; i <= 24; ++i) {
            float u = -1.f + 2.f * i / 24;
            float y = tongueTop + o.down * 0.35f * u * u;
            y = std::min(y, o.bottom(u * tongueW / o.halfW));
            tg.push_back({cx + lat * (1 - u * u) + u * tongueW, y});
        }
        for (int i = 24; i >= 0; --i) { float u = -1.f + 2.f * i / 24; tg.push_back({cx + u * tongueW, o.bottom(u * tongueW / o.halfW)}); }
        dl->AddConcavePolyFilled(tg.data(), (int)tg.size(), rgba(214, 92, 112));

        // Teeth: 8 visible per row, widths shrink toward the corners.
        auto teethRow = [&](bool upper, float visibleCm) {
            const int T = 8;
            const float rowHalf = o.halfW * 0.86f;
            float acc[T + 1]; float wsum = 0;
            static const float w[T] = {0.55f, 0.75f, 0.9f, 1.15f, 1.15f, 0.9f, 0.75f, 0.55f};
            acc[0] = 0; for (int i = 0; i < T; ++i) { wsum += w[i]; acc[i + 1] = wsum; }
            const float h = std::max(0.f, visibleCm) * s + (upper ? 0.35f : 0.2f) * o.up;
            for (int i = 0; i < T; ++i) {
                float u0 = -rowHalf / o.halfW + 2 * rowHalf / o.halfW * acc[i] / wsum;
                float u1 = -rowHalf / o.halfW + 2 * rowHalf / o.halfW * acc[i + 1] / wsum;
                float uc = 0.5f * (u0 + u1);
                float persp = 1.f - 0.35f * std::fabs(uc);
                std::vector<ImVec2> q;
                const int K = 6;
                for (int k = 0; k <= K; ++k) {             // gum side follows the lip line
                    float u = u0 + (u1 - u0) * k / K;
                    q.push_back({o.x(u), upper ? o.top(u) - 2 : o.bottom(u) + 2});
                }
                for (int k = K; k >= 0; --k) {             // biting edge, rounded corners
                    float u = u0 + (u1 - u0) * k / K;
                    float edgeRound = 1.f - 0.25f * std::pow(std::fabs((u - uc) / ((u1 - u0) * 0.5f)), 6.f);
                    float y = upper ? std::min(o.top(u) + h * persp * edgeRound, o.bottom(u))
                                    : std::max(o.bottom(u) - h * persp * edgeRound, o.top(u));
                    q.push_back({o.x(u), y});
                }
                int shade = 252 - (int)(30 * std::fabs(uc));
                dl->AddConcavePolyFilled(q.data(), (int)q.size(), rgba(shade, shade, shade - 6));
                dl->AddLine(q[0], q.back(), rgba(200, 196, 190), 1.0f);
            }
        };
        teethRow(false, m.lowerTeethShow);
        teethRow(true, m.upperTeethShow + 0.15f);
    }

    // ── Lips (lipstick) ──────────────────────────────────────────────────
    const float corner = o.halfW * (1.06f + 0.06f * spread);
    const float thickU = s * (0.42f + 0.25f * round_ - 0.12f * spread);
    const float thickL = s * (0.55f + 0.3f * round_ - 0.15f * spread);
    const float prot = std::max(pose[LIP_PROTRUDE], 0.6f * round_);
    // Pursed lips get fuller but never taller than the mouth is wide.
    const float thickUc = std::min(thickU, corner * 0.38f), thickLc = std::min(thickL, corner * 0.5f);
    const ImU32 lip = rgba(196, 16, 44), lipDark = rgba(130, 6, 26), lipHi = rgba(255, 120, 140, 170);

    std::vector<ImVec2> up, lo;
    for (int i = 0; i <= N; ++i) {                                   // outer upper: cupid's bow
        float u = -1.f + 2.f * i / N;
        float bow = 1.f - 0.28f * std::exp(-std::pow(u / 0.12f, 2.f)) + 0.12f * std::exp(-std::pow((std::fabs(u) - 0.3f) / 0.15f, 2.f));
        float env = std::pow(std::max(0.f, 1.f - std::pow(std::fabs(u), 2.2f)), 0.55f);
        up.push_back({cx + u * corner, o.top(u * o.halfW / corner) - thickUc * env * bow * (1.f + 0.2f * prot)});
    }
    for (int i = N; i >= 0; --i) { float u = -1.f + 2.f * i / N; up.push_back({o.x(u), o.top(u)}); }
    up.insert(up.begin() + N + 1, ImVec2(cx + corner, cy));
    dl->AddConcavePolyFilled(up.data(), (int)up.size(), lip);

    for (int i = 0; i <= N; ++i) {                                   // outer lower: full curve
        float u = -1.f + 2.f * i / N;
        float env = std::pow(std::max(0.f, 1.f - std::pow(std::fabs(u), 2.0f)), 0.6f);
        lo.push_back({cx + u * corner, o.bottom(u * o.halfW / corner) + thickLc * env * (1.f + 0.25f * prot)});
    }
    for (int i = N; i >= 0; --i) { float u = -1.f + 2.f * i / N; lo.push_back({o.x(u), o.bottom(u)}); }
    lo.insert(lo.begin() + N + 1, ImVec2(cx + corner, cy));
    dl->AddConcavePolyFilled(lo.data(), (int)lo.size(), lip);

    // Lip line / corners, gloss highlights.
    for (int i = 0; i < N; ++i) {
        float u0 = -1.f + 2.f * i / N, u1 = -1.f + 2.f * (i + 1) / N;
        if (gap <= 0.01f) dl->AddLine({o.x(u0), cy}, {o.x(u1), cy}, lipDark, 2.0f);
    }
    dl->AddCircleFilled({cx - corner, cy}, 2.5f, lipDark);
    dl->AddCircleFilled({cx + corner, cy}, 2.5f, lipDark);
    const float glossY = o.bottom(0) + thickL * 0.35f;
    dl->AddEllipseFilled({cx - o.halfW * 0.18f, glossY}, ImVec2(o.halfW * 0.22f, thickL * 0.12f), lipHi, 0.f, 24);
    dl->AddEllipseFilled({cx + o.halfW * 0.25f, glossY + 1}, ImVec2(o.halfW * 0.10f, thickL * 0.08f), lipHi, 0.f, 16);
    dl->AddEllipseFilled({cx + o.halfW * 0.22f, o.top(0.2f) - thickU * 0.55f}, ImVec2(o.halfW * 0.12f, thickU * 0.08f), rgba(255, 150, 165, 120), 0.f, 16);

    // ── Tongue out: pointed, over the lower lip ──────────────────────────
    if (m.tongueOut > 0.02f) {
        const float len = (0.4f + 1.6f * m.tongueOut) * s;
        const float baseY = o.bottom(0) - o.down * 0.4f;
        const float tipX = cx + pose[TIP_LAT] * 1.0f * s;
        const float tipY = baseY + len * (0.85f - 0.6f * std::clamp(pose[TIP_UP], -1.f, 1.f));
        const float halfBase = std::min(o.halfW * 0.6f, 1.15f * s);
        std::vector<ImVec2> t;
        const int K = 24;
        for (int k = 0; k <= K; ++k) {                  // left edge -> tip -> right edge
            float v = (float)k / K;
            float w = halfBase * std::pow(1.f - v, 0.75f);
            float x = cx + (tipX - cx) * v * v - w;
            float y = baseY + (tipY - baseY) * v;
            t.push_back({x, y});
        }
        for (int k = K; k >= 0; --k) {
            float v = (float)k / K;
            float w = halfBase * std::pow(1.f - v, 0.75f);
            float x = cx + (tipX - cx) * v * v + w;
            float y = baseY + (tipY - baseY) * v;
            t.push_back({x, y});
        }
        dl->AddConcavePolyFilled(t.data(), (int)t.size(), rgba(222, 86, 110));
        // Median groove + wet highlight.
        dl->AddBezierQuadratic({cx, baseY}, {cx + (tipX - cx) * 0.3f, baseY + (tipY - baseY) * 0.5f}, {tipX, tipY - (tipY - baseY) * 0.15f},
                               rgba(170, 50, 75), 2.0f);
        dl->AddEllipseFilled({cx + (tipX - cx) * 0.35f - halfBase * 0.3f, baseY + (tipY - baseY) * 0.4f},
                             ImVec2(halfBase * 0.18f, len * 0.12f), rgba(255, 170, 185, 110), 0.3f, 16);
    }
    (void)timeSec;
}

void drawSagittal(ImDrawList* dl, ImVec2 p0, ImVec2 size, const MouthShape& m) {
    dl->AddRectFilled(p0, p0 + size, rgba(28, 22, 30), 6.f);
    // cm -> px: x in [-1.6, 8.6], y in [-0.4, 10.6]
    const float s = std::min(size.x / 10.2f, size.y / 11.0f);
    auto P = [&](Vec2 v) { return ImVec2(p0.x + (v.x + 1.6f) * s, p0.y + size.y - (v.y + 0.4f) * s); };

    std::vector<ImVec2> wall;
    for (auto& v : m.outerWall) wall.push_back(P(v));
    // Soft tissue above the wall.
    for (size_t i = 1; i < wall.size(); ++i) dl->AddLine(wall[i - 1], wall[i], rgba(235, 150, 160), 4.f);

    std::vector<ImVec2> fl; for (auto& v : m.jawFloor) fl.push_back(P(v));
    if (fl.size() >= 3) dl->AddConvexPolyFilled(fl.data(), (int)fl.size(), rgba(200, 120, 130));
    std::vector<ImVec2> tg; for (auto& v : m.tongue) tg.push_back(P(v));
    if (tg.size() >= 3) dl->AddConvexPolyFilled(tg.data(), (int)tg.size(), rgba(222, 92, 112));
    ImVec2 ut[4], lt[4];
    for (int i = 0; i < 4; ++i) { ut[i] = P(m.upperTeeth[i]); lt[i] = P(m.lowerTeeth[i]); }
    dl->AddConvexPolyFilled(ut, 4, rgba(250, 250, 244));
    dl->AddConvexPolyFilled(lt, 4, rgba(250, 250, 244));
    dl->AddCircleFilled(P(m.upperLip), 0.32f * s, rgba(196, 16, 44));
    dl->AddCircleFilled(P(m.lowerLip), 0.36f * s, rgba(196, 16, 44));
    dl->AddCircleFilled(P(m.tip), 3.f, rgba(255, 220, 230));
    dl->AddText(ImVec2(p0.x + 6, p0.y + 4), rgba(200, 190, 210), "side view");
}

void drawAreaFunction(ImDrawList* dl, ImVec2 p0, ImVec2 size, const MouthShape& m, int sourceIndex) {
    dl->AddRectFilled(p0, p0 + size, rgba(22, 20, 28), 4.f);
    const int n = (int)m.area.size();
    if (n == 0) return;
    const float bw = size.x / n, mid = p0.y + size.y * 0.5f;
    for (int i = 0; i < n; ++i) {
        float r = std::sqrt(std::max(0.f, m.area[i]) / PI);          // radius of the equivalent tube
        float h = std::min(size.y * 0.48f, r * size.y * 0.32f);
        ImU32 c = i < sourceIndex ? rgba(90, 80, 100) : (m.area[i] < 0.05f ? rgba(255, 70, 90) : rgba(236, 120, 140));
        dl->AddRectFilled(ImVec2(p0.x + i * bw, mid - h), ImVec2(p0.x + (i + 1) * bw - 1, mid + h), c);
    }
    if (sourceIndex > 0) dl->AddLine(ImVec2(p0.x + sourceIndex * bw, p0.y), ImVec2(p0.x + sourceIndex * bw, p0.y + size.y), rgba(255, 210, 90), 2.f);
    dl->AddText(ImVec2(p0.x + 4, p0.y + 2), rgba(200, 190, 210), "glottis");
    dl->AddText(ImVec2(p0.x + size.x - 34, p0.y + 2), rgba(200, 190, 210), "lips");
}

} // namespace hotstuff_ui
