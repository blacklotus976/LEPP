// Timeline.cpp -- the main view: one vertical line of time, pitch across it. Where
// the song runs in parallel the line opens like a lens: variants side by side, what
// was there pushed aside, and it closes back to one line afterwards.
//
// The song is cut into SEGMENTS at every branch start and end. Inside a segment the
// layout holds still, so notes stay true rectangles. Between two segments a small gap
// of space (no time) lets the lanes curve to their new places. That works the same
// for any tree of branches, however deep and however they overlap.
#include "App.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>

using namespace ui;
using namespace med;

namespace {

struct Strip {
    Lane* lane = nullptr;
    Branch* branch = nullptr;        // the branch this lane is a variant of (nullptr = main)
    int laneIndex = -1;
    float x = 0.0f;                  // left edge in strip widths, relative to the centre line
    bool played = true;              // sounds at the moment
    int depth = 0;
    float pxFrom = 0, pxTo = 0;      // while the lens moves
};
struct Seg {
    double b0 = 0, b1 = 0;
    float y0 = 0, gap = 0, header = 0;   // y0 is below this segment's gap
    float total = 1, unit = 100;     // strips across, pixels per strip
    std::vector<Strip> strips;
    std::vector<std::pair<int, float>> centers;   // lane id -> its centre, even with no strip of its own
    std::vector<std::pair<float, float>> centerPx;   // from, to, while the lens moves
    float unitFrom = 0, unitTo = 0, yFrom = 0, yTo = 0;
    float centerOf(int lane) const { for (const auto& c : centers) if (c.first == lane) return c.second; return 0.0f; }
    bool has(int lane) const { for (const auto& c : centers) if (c.first == lane) return true; return false; }
};

std::vector<Seg> S;
std::unordered_map<int, int> parentLane;   // lane id -> lane id of its parent
float contentH = 0, beatH = 34, scrollY = 0, zoomX = 1, panX = 0;
int pitchLo = 36, pitchHi = 96;
uint64_t builtVersion = 0;
float builtW = 0, builtBeatH = 0;
size_t builtFold = 0;
bool needBuild = true, pitchManual = false;
bool usedPitch[128] = {};
Rectangle gridR{};                   // where strips are drawn
const float kRuler = 58, kKeys = 34;

// Chords per lane, recomputed when the song or what is shown changes.
std::unordered_map<int, std::vector<ChordRegion>> chords;
uint64_t chordVersion = 0;
size_t chordKey = 0;

enum class Drag { None, Move, ResizeTop, ResizeBottom, Box, Seek, Pan };
Drag drag = Drag::None;
struct Origin { Note* n; double start, len; int pitch; };
std::vector<Origin> origins;
Vector2 dragStart{};
double pressBeat = 0, anchorStart = 0, anchorLen = 0;
int pressPitch = 60, anchorPitch = 60, previewPitch = -1, previewLayer = 0;
bool dragMoved = false, dragSnapped = false;
Lane* dragLane = nullptr;
Lane* dropLane = nullptr;
double lastClickTime = 0; Vector2 lastClickPos{};
double defaultLen = 1.0;
double cursorBeat = 0;

// ── Layout ───────────────────────────────────────────────────────────────────
bool laneHasNotes(const Lane& l, double a, double b) {
    auto it = std::lower_bound(l.notes.begin(), l.notes.end(), a - l.maxLen, [](const Note& n, double v) { return n.start < v; });
    for (; it != l.notes.end() && it->start < b; ++it) if (it->end() > a + 1e-9) return true;
    return false;
}
struct Kid { Lane* lane; Branch* branch; int index; };
void kidsOf(Lane& l, double mid, std::vector<Kid>& out) {
    out.clear();
    for (Branch& b : l.branches) {
        if (!(mid >= b.start && mid < b.end) || b.lanes.empty()) continue;
        if (G.foldedBranches.count(b.id)) {
            const int v = std::clamp(b.playedLane(), 0, (int)b.lanes.size() - 1);
            out.push_back({ &b.lanes[(size_t)v], &b, v });
        } else for (int i = 0; i < (int)b.lanes.size(); ++i) out.push_back({ &b.lanes[(size_t)i], &b, i });
    }
}
float measure(Lane& l, double a, double b) {
    const double mid = (a + b) * 0.5;
    std::vector<Kid> kids; kidsOf(l, mid, kids);
    if (kids.empty()) return 1.0f;
    float w = laneHasNotes(l, a, b) ? 1.0f : 0.0f;
    for (const Kid& k : kids) w += measure(*k.lane, a, b);
    return std::max(w, 1.0f);
}
void place(Lane& l, Branch* parentBranch, int index, bool played, int depth, double a, double b, float cx, Seg& s) {
    const double mid = (a + b) * 0.5;
    s.centers.push_back({ l.id, cx });
    std::vector<Kid> kids; kidsOf(l, mid, kids);
    const bool base = kids.empty() || laneHasNotes(l, a, b);
    float width = kids.empty() ? 1.0f : (base ? 1.0f : 0.0f);
    std::vector<float> w(kids.size());
    for (size_t i = 0; i < kids.size(); ++i) { w[i] = measure(*kids[i].lane, a, b); width += w[i]; }
    float x = cx - width * 0.5f;
    // Half the variants go left of the line, half right.
    const size_t split = kids.size() / 2;
    for (size_t i = 0; i < split; ++i) {
        const bool p = played && kids[i].index == kids[i].branch->playedLane();
        place(*kids[i].lane, kids[i].branch, kids[i].index, p, depth + 1, a, b, x + w[i] * 0.5f, s);
        x += w[i];
    }
    if (base) {
        Strip st; st.lane = &l; st.branch = parentBranch; st.laneIndex = index; st.x = x; st.played = played; st.depth = depth;
        s.strips.push_back(st);
        x += 1.0f;
    }
    for (size_t i = split; i < kids.size(); ++i) {
        const bool p = played && kids[i].index == kids[i].branch->playedLane();
        place(*kids[i].lane, kids[i].branch, kids[i].index, p, depth + 1, a, b, x + w[i] * 0.5f, s);
        x += w[i];
    }
}
bool sameLayout(const Seg& a, const Seg& b) {
    if (a.strips.size() != b.strips.size()) return false;
    for (size_t i = 0; i < a.strips.size(); ++i)
        if (a.strips[i].lane != b.strips[i].lane || std::fabs(a.strips[i].x - b.strips[i].x) > 1e-4f) return false;
    return true;
}
// The lens breathes: when a block opens, closes or changes, everything slides to its new
// place from where it was, and neighbours lean out of the way.
double animStart = -1.0;
size_t structKey = 0;
struct OldSeg { double b0, b1; float unit, y0; std::vector<std::pair<int, float>> centers; };
void animTick() {
    if (animStart < 0.0) return;
    const float t = (float)((GetTime() - animStart) / 0.38);
    const bool done = t >= 1.f;
    const float u = std::min(t, 1.f) - 1.f, e = done ? 1.f : 1.f + 1.9f * u * u * u + 0.9f * u * u;   // settles with a slight give
    for (Seg& s : S) {
        s.unit = std::max(1.f, s.unitFrom + (s.unitTo - s.unitFrom) * e);
        s.y0 = s.yFrom + (s.yTo - s.yFrom) * e;
        for (Strip& st : s.strips) st.x = (st.pxFrom + (st.pxTo - st.pxFrom) * e) / s.unit;
        for (size_t i = 0; i < s.centers.size(); ++i) s.centers[i].second = (s.centerPx[i].first + (s.centerPx[i].second - s.centerPx[i].first) * e) / s.unit;
    }
    if (done) animStart = -1.0;
}
void build(float viewW) {
    Doc& d = G.doc;
    size_t key = G.foldedBranches.size();
    // The keys always hold every note there is, unless you zoomed them yourself.
    {
        int lo = 127, hi = 0;
        std::fill(usedPitch, usedPitch + 128, false);
        d.forEachLane([&](const Lane& l) { for (const Note& n : l.notes) { usedPitch[n.pitch] = true; lo = std::min<int>(lo, n.pitch); hi = std::max<int>(hi, n.pitch); } });
        if (lo > hi) { lo = 48; hi = 84; }
        if (hi - lo < 24) { const int mid = (lo + hi) / 2; lo = mid - 12; hi = mid + 12; }
        if (!pitchManual) { pitchLo = std::clamp(lo - 2, 0, 127); pitchHi = std::clamp(hi + 2, 0, 127); }
    }
    d.forEachLane([&](Lane& l) { key = key * 31 + (size_t)l.id; for (Branch& b : l.branches) key = key * 37 + (size_t)b.id + (size_t)std::lround(b.start * 8) * 5 + (size_t)std::lround(b.end * 8) * 3; });
    // Rebuilt while still moving: carry on from where it is now.
    const bool animate = (key != structKey || animStart >= 0.0) && !S.empty();
    structKey = key;
    std::vector<OldSeg> old;
    if (animate) for (const Seg& s : S) old.push_back({ s.b0, s.b1, s.unit, s.y0, s.centers });
    S.clear();
    parentLane.clear();
    std::vector<double> cuts = { 0.0, std::max(1.0, d.endBeat) };
    d.forEachLane([&](Lane& l) {
        for (Branch& b : l.branches) {
            cuts.push_back(b.start); cuts.push_back(b.end);
            for (Lane& c : b.lanes) parentLane[c.id] = l.id;
        }
    });
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) { return std::fabs(a - b) < 1e-6; }), cuts.end());
    float y = 0;
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        Seg s; s.b0 = cuts[i]; s.b1 = cuts[i + 1];
        if (s.b1 - s.b0 < 1e-6) continue;
        s.total = measure(d.root, s.b0, s.b1);
        place(d.root, nullptr, -1, true, 0, s.b0, s.b1, 0.0f, s);
        s.unit = viewW * zoomX / std::max(1.0f, s.total);
        if (!S.empty() && !sameLayout(S.back(), s)) {
            const float wa = S.back().total * S.back().unit, wb = s.total * s.unit;
            s.gap = std::clamp(std::fabs(wa - wb) * 0.34f, 120.0f, 240.0f);
            bool fresh = false;
            for (const Strip& st : s.strips) if (st.branch && !S.back().has(st.lane->id)) fresh = true;
            s.header = fresh ? 28.0f : 0.0f;
        }
        y += s.gap + s.header;
        s.y0 = y;
        y += (float)(s.b1 - s.b0) * beatH;
        S.push_back(std::move(s));
    }
    contentH = y;
    if (animate) {
        for (Seg& s : S) {
            const double mid = (s.b0 + s.b1) * 0.5;
            const OldSeg* o = &old.back();
            for (const OldSeg& c : old) if (mid >= c.b0 && mid < c.b1) { o = &c; break; }
            const auto oldCenter = [&](int lane, float fallbackPx) {
                for (int cur = lane; cur != 0;) {
                    for (const auto& c : o->centers) if (c.first == cur) return c.second * o->unit;
                    auto it = parentLane.find(cur);
                    cur = it == parentLane.end() ? 0 : it->second;
                }
                return fallbackPx;
            };
            s.unitTo = s.unit; s.unitFrom = o->unit; s.yTo = s.y0;
            s.yFrom = o->y0 + (float)(std::clamp(s.b0, o->b0, o->b1) - o->b0) * beatH;
            for (Strip& st : s.strips) {
                st.pxTo = st.x * s.unit;
                // A strip that is new grows out of the middle of the one it came from.
                st.pxFrom = oldCenter(st.lane->id, st.pxTo + s.unit * 0.5f) - o->unit * 0.5f;
            }
            s.centerPx.clear();
            for (const auto& c : s.centers) s.centerPx.push_back({ oldCenter(c.first, c.second * s.unit), c.second * s.unit });
        }
        animStart = GetTime();
        animTick();
    }
}

// ── Coordinates ──────────────────────────────────────────────────────────────
float centerX() { return gridR.x + gridR.width * 0.5f + panX; }
float stripLeft(const Seg& s, const Strip& st) { return centerX() + st.x * s.unit; }
float beatYin(const Seg& s, double beat) { return gridR.y + s.y0 + (float)(beat - s.b0) * beatH - scrollY; }
float pitchWidth(const Seg& s) { return s.unit / (float)(pitchHi - pitchLo + 1); }
int segAtBeat(double beat) {
    int lo = 0, hi = (int)S.size() - 1;
    while (lo < hi) { const int m = (lo + hi + 1) / 2; if (S[(size_t)m].b0 <= beat) lo = m; else hi = m - 1; }
    return lo;
}
float beatToScreen(double beat) { return S.empty() ? 0.f : beatYin(S[(size_t)segAtBeat(beat)], beat); }
struct Loc { bool ok = false; int seg = -1, strip = -1; double beat = 0; int pitch = 60; };
Loc locate(Vector2 m) {
    Loc l;
    if (S.empty()) return l;
    const float ly = m.y - gridR.y + scrollY;
    int lo = 0, hi = (int)S.size() - 1;
    while (lo < hi) { const int k = (lo + hi + 1) / 2; if (S[(size_t)k].y0 <= ly) lo = k; else hi = k - 1; }
    const Seg& s = S[(size_t)lo];
    if (ly < s.y0) { l.beat = s.b0; l.seg = lo; return l; }        // in a gap: no time here
    l.seg = lo;
    l.beat = std::clamp(s.b0 + (ly - s.y0) / beatH, s.b0, s.b1);
    for (int i = 0; i < (int)s.strips.size(); ++i) {
        const float x0 = stripLeft(s, s.strips[(size_t)i]);
        if (m.x >= x0 && m.x < x0 + s.unit) {
            l.strip = i;
            l.pitch = std::clamp(pitchLo + (int)std::floor((m.x - x0) / pitchWidth(s)), 0, 127);
            l.ok = true;
            break;
        }
    }
    return l;
}
double snapBeat(double b) {
    if (G.gridBeats <= 0.0) return b;
    return std::round(b / G.gridBeats) * G.gridBeats;
}
int snapPitch(int p, double beat) {
    if (!G.snapScale || G.doc.homes.empty()) return p;
    const tonal::Scale sc = currentScaleAt(beat);
    for (int d = 0; d < 7; ++d) {
        if (sc.contains(p + d)) return p + d;
        if (sc.contains(p - d)) return p - d;
    }
    return p;
}
bool layerShown(const Layer& l) { return !l.hidden; }
bool layerEditable(const Doc& d, int i) { return i >= 0 && i < (int)d.layers.size() && d.layers[(size_t)i].editing && !d.layers[(size_t)i].hidden; }

Note* noteAt(Lane& lane, double beat, int pitch, float pxTol) {
    Doc& d = G.doc;
    const double tol = pxTol / beatH;
    Note* best = nullptr;
    auto it = std::lower_bound(lane.notes.begin(), lane.notes.end(), beat - lane.maxLen - tol, [](const Note& n, double v) { return n.start < v; });
    for (; it != lane.notes.end() && it->start <= beat + tol; ++it)
        if (it->pitch == pitch && it->end() + tol > beat && layerEditable(d, it->layer)) best = &*it;
    return best;
}

Color chordTint(int root) {
    const float h = root * 30.0f;
    return ColorFromHSV(h, 0.55f, 0.6f);
}

// ── Drawing ──────────────────────────────────────────────────────────────────
float laneEase(int kind, float t) {
    // kind 0: moves; 1: opens (rounded like the top of a circle); 2: closes.
    if (kind == 1) return std::sqrt(std::max(0.f, 1.f - (1.f - t) * (1.f - t)));
    if (kind == 2) return 1.f - std::sqrt(std::max(0.f, 1.f - t * t));
    return t * t * t * (t * (t * 6.f - 15.f) + 10.f);
}
// The note lines run straight down the timeline. Where a block opens each line divides,
// one curve per version, and they come back together where it closes.
void noteLines(float l0, float r0, float l1, float r1, float y0, float y1, int kind) {
    if (y1 < gridR.y || y0 > gridR.y + gridR.height) return;
    const int n = pitchHi - pitchLo + 1;
    const float wMin = std::min(r0 - l0, r1 - l1) / (float)n;
    const int steps = 22;
    for (int p = pitchLo; p <= pitchHi; ++p) {
        const bool c = p % 12 == 0;
        if (!c && wMin < 6.f) continue;
        const float u = (float)(p - pitchLo) / (float)n;
        const float a = l0 + (r0 - l0) * u, b = l1 + (r1 - l1) * u;
        Vector2 prev{ a, y0 };
        for (int i = 1; i <= steps; ++i) {
            const float t = (float)i / steps;
            const Vector2 q{ a + (b - a) * laneEase(kind, t), y0 + (y1 - y0) * t };
            DrawLineEx(prev, q, 1.f, rgb(255, 255, 255, c ? 30 : 12));
            prev = q;
        }
    }
}
void ribbon(float l0, float r0, float l1, float r1, float y0, float y1, Color fill, Color edge, int kind) {
    const int steps = 36;
    const auto ease = [&](float t) {
        return laneEase(kind, t);
    };
    float pl = l0, pr = r0, py = y0;
    for (int i = 1; i <= steps; ++i) {
        const float t = (float)i / steps, e = ease(t);
        const float nl = l0 + (l1 - l0) * e, nr = r0 + (r1 - r0) * e, ny = y0 + (y1 - y0) * t;
        DrawTriangle(Vector2{ pl, py }, Vector2{ nl, ny }, Vector2{ nr, ny }, fill);
        DrawTriangle(Vector2{ pl, py }, Vector2{ nr, ny }, Vector2{ pr, py }, fill);
        DrawLineEx(Vector2{ pl, py }, Vector2{ nl, ny }, 1.6f, edge);
        DrawLineEx(Vector2{ pr, py }, Vector2{ nr, ny }, 1.6f, edge);
        pl = nl; pr = nr; py = ny;
    }
}
int ancestorIn(const Seg& s, int lane) {
    int cur = lane;
    while (cur != 0 && !s.has(cur)) { auto it = parentLane.find(cur); cur = it == parentLane.end() ? 0 : it->second; }
    return cur;
}
Color depthEdge(int depth) {
    static const Color c[4] = { rgb(78, 81, 92), rgb(96, 100, 114), rgb(110, 116, 132), rgb(124, 130, 148) };
    return c[std::clamp(depth, 0, 3)];
}
void drawGap(const Seg& a, const Seg& b) {
    const float yA = beatYin(a, a.b1), yB = gridR.y + b.y0 - b.header - scrollY;
    if (yB < gridR.y - 2 || yA > gridR.y + gridR.height + 2) { /* still draw header below */ }
    for (const Strip& st : b.strips) {
        const float l1 = stripLeft(b, st), r1 = l1 + b.unit;
        float l0, r0; int kind;
        const Strip* old = nullptr;
        for (const Strip& o : a.strips) if (o.lane == st.lane) old = &o;
        if (old) { l0 = stripLeft(a, *old); r0 = l0 + a.unit; kind = 0; }
        else {
            const int anc = ancestorIn(a, st.lane->id);
            // A new version starts as the whole strip it came from, so every note line divides.
            const float c = centerX() + (anc ? a.centerOf(anc) : 0.0f) * a.unit;
            l0 = c - a.unit * 0.5f; r0 = c + a.unit * 0.5f;
            kind = 1;
        }
        const Color fill = st.played ? T.strip : T.stripDim;
        ribbon(l0, r0, l1, r1, yA, yB, fill, depthEdge(st.depth), kind);
        noteLines(l0, r0, l1, r1, yA, yB, kind);
        if (b.header > 0) {
            DrawRectangleRec(Rectangle{ l1, yB, b.unit, b.header + 1 }, fill);
            noteLines(l1, r1, l1, r1, yB, yB + b.header, 0);
        }
    }
    for (const Strip& st : a.strips) {
        bool stays = false;
        for (const Strip& n : b.strips) if (n.lane == st.lane) stays = true;
        if (stays) continue;
        const int anc = ancestorIn(b, st.lane->id);
        const float c = centerX() + (anc ? b.centerOf(anc) : 0.0f) * b.unit;
        const float l0 = stripLeft(a, st);
        const float hw = b.unit * 0.5f;
        ribbon(l0, l0 + a.unit, c - hw, c + hw, yA, yB + b.header, st.played ? T.strip : T.stripDim, depthEdge(st.depth), 2);
        noteLines(l0, l0 + a.unit, c - hw, c + hw, yA, yB + b.header, 2);
    }
}
void drawStripGrid(const Seg& s, const Strip& st, float yTop, float yBot) {
    const float x0 = stripLeft(s, st), pw = pitchWidth(s);
    const bool grid = G.gridBeats > 0.0;
    if (pw >= 2.5f)
        for (int p = pitchLo; p <= pitchHi; ++p) {
            const float x = x0 + (p - pitchLo) * pw;
            if (grid) {
                const int pc = p % 12;
                if (pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10) DrawRectangleRec(Rectangle{ x, yTop, pw, yBot - yTop }, rgb(0, 0, 0, 45));
            }
            if (p % 12 == 0) DrawLineEx(Vector2{ x, yTop }, Vector2{ x, yBot }, 1.f, rgb(255, 255, 255, 30));
            else if (pw >= 7.f) DrawLineEx(Vector2{ x, yTop }, Vector2{ x, yBot }, 1.f, rgb(255, 255, 255, 12));   // every note has its line
        }
    if (grid) {
        const double first = std::floor(std::max(s.b0, (double)0) / G.gridBeats) * G.gridBeats;
        const double beatTop = s.b0 + std::max(0.f, (yTop - beatYin(s, s.b0))) / beatH;
        double b = std::max(first, std::floor(beatTop / G.gridBeats) * G.gridBeats);
        if (G.gridBeats * beatH >= 4.f)
            for (; b <= s.b1 + 1e-9; b += G.gridBeats) {
                const float y = beatYin(s, b);
                if (y < yTop) continue;
                if (y > yBot) break;
                DrawLineEx(Vector2{ x0, y }, Vector2{ x0 + s.unit, y }, 1.f, rgb(255, 255, 255, 22));
            }
        for (int bi = G.doc.barAt(std::max(s.b0, beatTop)); bi < (int)G.doc.bars().size(); ++bi) {
            const Bar& bar = G.doc.bars()[(size_t)bi];
            if (bar.start > s.b1) break;
            const float y = beatYin(s, bar.start);
            if (y > yBot) break;
            if (y >= yTop) DrawLineEx(Vector2{ x0, y }, Vector2{ x0 + s.unit, y }, 1.f, rgb(255, 255, 255, 60));
        }
    }
    // While the paper is open its own grid shows here, bar by bar. Only a picture: no note moves.
    if (G.showPaper && !grid) {
        const double beatTop = s.b0 + std::max(0.f, (yTop - beatYin(s, s.b0))) / beatH;
        for (int bi = G.doc.barAt(std::max(s.b0, beatTop)); bi < (int)G.doc.bars().size(); ++bi) {
            const Bar& bar = G.doc.bars()[(size_t)bi];
            if (bar.start > s.b1) break;
            const float y = beatYin(s, bar.start);
            if (y > yBot) break;
            if (y >= yTop) DrawLineEx(Vector2{ x0, y }, Vector2{ x0 + s.unit, y }, 1.f, rgb(255, 255, 255, 60));
            const int cells = G.doc.gridOfBar(bi);
            const double step = bar.beats / cells;
            if (step * beatH < 4.f) continue;
            for (int c = 1; c < cells; ++c) {
                const double b = bar.start + c * step;
                if (b < s.b0 || b > s.b1) continue;
                const float yc = beatYin(s, b);
                if (yc >= yTop && yc <= yBot) DrawLineEx(Vector2{ x0, yc }, Vector2{ x0 + s.unit, yc }, 1.f, rgb(236, 226, 200, 24));
            }
        }
    }
}
void drawChordsIn(const Seg& s, const Strip& st, double vis0, double vis1, float yTop, float yBot) {
    auto it = chords.find(st.lane->id);
    if (it == chords.end()) return;
    const auto& rs = it->second;
    auto r = std::lower_bound(rs.begin(), rs.end(), vis0, [](const ChordRegion& x, double v) { return x.end < v; });
    const float x0 = stripLeft(s, st);
    const bool hasScale = !G.doc.homes.empty();
    for (; r != rs.end() && r->start < vis1; ++r) {
        const float y0 = std::max(beatYin(s, std::max(r->start, s.b0)), yTop), y1 = std::min(beatYin(s, std::min(r->end, s.b1)), yBot);
        if (y1 <= y0) continue;
        const ChordName name = nameChord(r->pcs, r->bass);
        const Color tint = chordTint(name.root);
        DrawRectangleRec(Rectangle{ x0, y0, s.unit, y1 - y0 }, alpha(tint, 0.05f));
        DrawRectangleRec(Rectangle{ x0, y0, 2, y1 - y0 }, alpha(tint, 0.7f));
        std::string label;
        if (y1 - y0 >= 12.f && s.unit > 90.f) {
            label = chordText(r->pcs, r->bass);
            if (hasScale) { const std::string rom = tonal::romanOf(r->pcs, currentScaleAt(r->start), r->bass); if (!rom.empty()) label = rom + "   " + label; }
            text(label, x0 + 7, y0 + 1, 12, alpha(mixc(tint, WHITE, 0.55f), 0.95f));
        }
        const Vector2 m = mouse();
        if (m.x >= x0 && m.x < x0 + 110 && m.y >= y0 && m.y < y1 && over(gridR) && drag == Drag::None)
            tooltip(chordText(r->pcs, r->bass) + (hasScale ? "\n" + tonal::romanOf(r->pcs, currentScaleAt(r->start), r->bass) + " in " + currentScaleAt(r->start).name() : std::string()) + "\nFound from the notes sounding here");
    }
}
void drawNotesIn(const Seg& s, const Strip& st, double vis0, double vis1, double playBeat) {
    const Doc& d = G.doc;
    const float x0 = stripLeft(s, st), pw = pitchWidth(s);
    const auto& notes = st.lane->notes;
    auto it = notes.begin();
    const bool scanAll = drag == Drag::Move || drag == Drag::ResizeTop || drag == Drag::ResizeBottom;
    if (!scanAll) it = std::lower_bound(notes.begin(), notes.end(), vis0 - st.lane->maxLen, [](const Note& n, double v) { return n.start < v; });
    const bool playing = G.player.playing();
    for (; it != notes.end(); ++it) {
        const Note& n = *it;
        if (n.start >= vis1) { if (scanAll) continue; break; }
        if (n.end() <= vis0 || n.pitch < pitchLo || n.pitch > pitchHi || n.layer >= d.layers.size()) continue;
        const Layer& l = d.layers[n.layer];
        if (!layerShown(l)) continue;
        const bool editable = l.editing;
        if (!editable && !G.ghostOthers) continue;
        const float y0 = beatYin(s, std::max(n.start, s.b0)), y1 = beatYin(s, std::min(n.end(), s.b1));
        const Rectangle r{ x0 + (n.pitch - pitchLo) * pw + (pw >= 5.f ? 1.f : 0.f), y0, std::max(1.0f, pw - (pw >= 5.f ? 2.f : 0.5f)), std::max(1.5f, y1 - y0 - 1.0f) };   // inside its own line
        Color c = fromU32(l.color);
        float a = 0.62f + 0.38f * (n.playVel() / 127.0f);
        if (!editable) a = 0.16f;
        if (!st.played) { c = mixc(c, rgb(120, 120, 130), 0.45f); a *= 0.75f; }
        const bool audible = d.layerAudible(n.layer);
        if (!audible) c = mixc(c, rgb(70, 70, 76), 0.7f);
        a *= editable ? (0.4f + 0.6f * std::min(1.f, l.gain)) : 1.f;
        const bool soundingNow = playing && st.played && audible && playBeat >= n.start && playBeat < n.end();
        if (soundingNow) { c = mixc(c, WHITE, 0.5f); a = 1.0f; }
        DrawRectangleRec(r, alpha(c, a));
        if (n.sel) DrawRectangleLinesEx(r, 1.6f, WHITE);
        if (n.amp != 1.0f && r.width >= 4.f) DrawRectangleRec(Rectangle{ r.x, r.y, r.width, 2 }, n.amp > 1.0f ? rgb(255, 255, 255) : rgb(20, 20, 24));   // has its own amp
        if (pw >= 17.f && r.height >= 13.f && editable) text(pitchText(n.pitch), r.x + 2, r.y + 1, 11, rgb(10, 10, 12, 220));
    }
}
void drawKeys(const Seg& s, float y) {
    for (const Strip& st : s.strips) {
        const float x0 = stripLeft(s, st);
        if (x0 + s.unit < gridR.x || x0 > gridR.x + gridR.width) continue;
        pianoStrip(x0, y, s.unit, kKeys - 2, pitchLo, pitchHi, usedPitch);
    }
}
void drawChips(const Seg& s, float viewTop) {
    // Every variant shows its name and what it does, stuck to the top of the view
    // while you are inside it.
    const float top = gridR.y + s.y0 - scrollY - 26;
    const float bottom = beatYin(s, s.b1) - 26;
    const float y = std::clamp(top, std::min(viewTop, bottom), std::max(top, std::min(viewTop, bottom)));
    if (y < viewTop - 28 || y > gridR.y + gridR.height) return;
    for (const Strip& st : s.strips) {
        if (!st.branch) continue;
        const float x0 = stripLeft(s, st);
        const float w = std::min(s.unit - 4, 300.f);
        const Rectangle r{ x0 + 2, y + 2, w, 22 };
        DrawRectangleRounded(r, 0.15f, 4, st.played ? rgb(46, 56, 74) : rgb(34, 36, 41));
        const bool isExport = st.branch->exportLane == st.laneIndex;
        const float bw = 22;
        const bool room = w > 90;
        if (room) {
            if (iconToggle(Rectangle{ r.x + r.width - bw - 2, r.y + 2, bw, 18 }, "E", isExport, T.good)) { snapshot(); st.branch->exportLane = st.laneIndex; changed(); }
            hoverTip(Rectangle{ r.x + r.width - bw - 2, r.y + 2, bw, 18 }, "Use this variant when storing a .mid");
            const bool listening = st.branch->playedLane() == st.laneIndex;
            if (iconToggle(Rectangle{ r.x + r.width - 2 * bw - 4, r.y + 2, bw, 18 }, "L", listening, T.accent)) {
                st.branch->listenLane = listening && st.branch->listenLane >= 0 ? -1 : st.laneIndex;
                G.compiledVersion = 0; G.dirty = true; ++G.version;
            }
            hoverTip(Rectangle{ r.x + r.width - 2 * bw - 4, r.y + 2, bw, 18 }, "Listen to this variant (the .mid choice stays as it is)");
        }
        textFit(st.lane->name, Rectangle{ r.x + 7, r.y, r.width - (room ? 2 * bw + 12 : 10), r.height }, 13, st.played ? T.text : T.dim);
        if (pressed(r)) { G.targetLane = st.lane->id; consumeClick(); }
    }
}
void drawRuler(Rectangle area) {
    DrawRectangleRec(Rectangle{ area.x, gridR.y, kRuler, gridR.height }, T.panel);
    const Doc& d = G.doc;
    if (S.empty()) return;
    Loc top = locate(Vector2{ gridR.x, gridR.y });
    Loc bot = locate(Vector2{ gridR.x, gridR.y + gridR.height });
    float lastY = -100;
    for (int bi = d.barAt(top.beat); bi < (int)d.bars().size(); ++bi) {
        const Bar& bar = d.bars()[(size_t)bi];
        if (bar.start > bot.beat + 1) break;
        const float y = beatToScreen(bar.start);
        if (y < gridR.y - 2) continue;
        DrawLineEx(Vector2{ area.x + kRuler - 8, y }, Vector2{ area.x + kRuler, y }, 1.f, T.line);
        if (y - lastY >= 18.f) {
            text(std::to_string(bi + 1), area.x + kRuler - 11, y - 1, 13, T.dim, 1);
            lastY = y;
        }
    }
}

void beginDragNote(Note& n, Lane& lane, Drag mode, const Loc& l) {
    drag = mode;
    dragStart = mouse();
    pressBeat = l.beat; pressPitch = l.pitch;
    anchorStart = n.start; anchorLen = n.len; anchorPitch = n.pitch;
    dragMoved = false;
    dragLane = &lane; dropLane = &lane;
    origins.clear();
    G.doc.forEachLane([&](Lane& x) { for (Note& o : x.notes) if (o.sel) origins.push_back({ &o, o.start, o.len, o.pitch }); });
    previewPitch = -1; previewLayer = n.layer;
}
void addNoteAt(const Loc& l, bool startDrag) {
    Doc& d = G.doc;
    if (l.seg < 0 || l.strip < 0) return;
    Lane& lane = *S[(size_t)l.seg].strips[(size_t)l.strip].lane;
    const int layer = ensureActiveLayer();
    snapshot();
    d.clearSelection();
    const double start = std::max(0.0, G.gridBeats > 0 ? std::floor(l.beat / G.gridBeats + 1e-6) * G.gridBeats : l.beat);
    const double len = G.gridBeats > 0 ? std::max(G.gridBeats, defaultLen) : defaultLen;
    Note& n = d.addNote(lane, snapPitch(l.pitch, start), layer, start, len);
    n.sel = true;
    previewNote(layer, n.pitch, true);
    previewPitch = n.pitch; previewLayer = layer;
    G.targetLane = lane.id;
    if (startDrag) {
        const int keep = previewPitch;
        beginDragNote(n, lane, Drag::ResizeBottom, l);
        previewPitch = keep;
        dragMoved = true;
    } else { changed(); }
}

void finishDrag() {
    Doc& d = G.doc;
    if (previewPitch >= 0) { previewNote(previewLayer, previewPitch, false); previewPitch = -1; }
    if (drag == Drag::Move && dragMoved && dropLane && dropLane != dragLane) {
        // Dropped on another variant: the notes move there.
        std::vector<Note> moved;
        auto& src = dragLane->notes;
        for (const Note& n : src) if (n.sel) moved.push_back(n);
        src.erase(std::remove_if(src.begin(), src.end(), [](const Note& n) { return n.sel; }), src.end());
        dropLane->notes.insert(dropLane->notes.end(), moved.begin(), moved.end());
        G.targetLane = dropLane->id;
    }
    if (dragMoved) {
        double lenSum = 0; for (const Origin& o : origins) lenSum += 0;
        (void)lenSum;
        if (drag == Drag::ResizeBottom || drag == Drag::ResizeTop) for (const Origin& o : origins) if (o.n) { defaultLen = o.n->len; break; }
        d.sortAll();
        d.noteContentEnd();
        changed();
    }
    origins.clear();
    drag = Drag::None;
}

} // namespace

void pianoStrip(float x, float y, float w, float h, int lo, int hi, const bool* used) {
    const float pw = w / (float)(hi - lo + 1);
    DrawRectangleRec(Rectangle{ x, y, w, h }, rgb(232, 230, 222));
    const Color seam = rgb(150, 148, 142), mark = rgb(74, 136, 228);
    for (int p = lo; p <= hi; ++p) {
        const int pc = p % 12;
        const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
        const float kx = x + (p - lo) * pw;
        if (black) {
            DrawLineEx(Vector2{ kx + pw * 0.5f, y + h * 0.6f }, Vector2{ kx + pw * 0.5f, y + h }, 1.f, seam);
            DrawRectangleRec(Rectangle{ kx, y, std::max(1.f, pw), h * 0.6f }, rgb(26, 26, 30));
        } else if (pc == 0 || pc == 5) DrawLineEx(Vector2{ kx, y }, Vector2{ kx, y + h }, 1.f, seam);
        // A note in use is marked at the key's lower edge, so the colour never hides the key.
        if (used && used[p]) DrawRectangleRec(Rectangle{ kx + (pw > 4.f ? 1.f : 0.f), y + h - 5, std::max(1.f, pw - (pw > 4.f ? 2.f : 0.f)), 5 }, mark);
        if (pc == 0 && pw * 12 > 34) text(pitchText(p), kx + 2, y + h - 19, 11, rgb(60, 60, 66));
    }
}

// ─────────────────────────────────────────────────────────────────────────────
void timelineInvalidate() { needBuild = true; }
double timelineCursorBeat() { return cursorBeat; }
double timelineTopBeat() {
    if (S.empty()) return 0.0;
    for (size_t i = S.size(); i-- > 0;)
        if (scrollY >= S[i].y0) return std::min(S[i].b1, S[i].b0 + (double)(scrollY - S[i].y0) / beatH);
    return S[0].b0;
}
void timelineFocusBeat(double beat) {
    if (S.empty()) return;
    const float y = S[(size_t)segAtBeat(beat)].y0 + (float)(beat - S[(size_t)segAtBeat(beat)].b0) * beatH;
    scrollY = std::max(0.f, y - gridR.height * 0.25f);
}
void resetViewForSong() {
    const Doc& d = G.doc;
    int lo = 127, hi = 0;
    d.forEachLane([&](const Lane& l) { for (const Note& n : l.notes) { lo = std::min<int>(lo, n.pitch); hi = std::max<int>(hi, n.pitch); } });
    if (lo > hi) { lo = 48; hi = 84; }
    if (hi - lo < 24) { const int mid = (lo + hi) / 2; lo = mid - 12; hi = mid + 12; }
    pitchLo = std::max(0, lo - 2); pitchHi = std::min(127, hi + 2);
    pitchManual = false;
    scrollY = 0; panX = 0; zoomX = 1;
    needBuild = true;
    S.clear(); animStart = -1.0;   // another song: nothing to slide from
}
void timelineFit() { resetViewForSong(); }

void drawTimeline(Rectangle area) {
    Doc& d = G.doc;
    DrawRectangleRec(area, T.bg);
    gridR = Rectangle{ area.x + kRuler, area.y + kKeys, area.width - kRuler, area.height - kKeys };

    size_t foldKey = G.foldedBranches.size();
    for (int f : G.foldedBranches) foldKey = foldKey * 31 + (size_t)f;
    if (needBuild || (builtVersion != G.version && drag == Drag::None) || std::fabs(builtW - gridR.width) > 0.5f || builtBeatH != beatH || builtFold != foldKey) {
        build(gridR.width);
        builtVersion = G.version; builtW = gridR.width; builtBeatH = beatH; builtFold = foldKey; needBuild = false;
    }
    if (S.empty()) return;
    animTick();

    // Chords: only what is shown and worked on. Not while something is being dragged.
    size_t ck = 0;
    for (const Layer& l : d.layers) ck = ck * 3 + (l.editing && !l.hidden ? 1 : 0);
    if (G.showChords && drag == Drag::None && (chordVersion != G.version || chordKey != ck)) {
        chords.clear();
        d.forEachLane([&](const Lane& l) { chordRegions(l, d.layers, chords[l.id]); });
        chordVersion = G.version; chordKey = ck;
    }

    // The paper scrolled: come to the same place.
    if (G.linkScroll && G.linkFrom == 2) {
        const Seg& s = S[(size_t)segAtBeat(G.linkBeat)];
        scrollY = s.y0 + (float)(G.linkBeat - s.b0) * beatH;
        G.linkFrom = 0;
    }
    const float scrollBefore = scrollY;
    // Wheel: time; Ctrl: zoom time; Shift: zoom across; Alt: more or fewer pitches.
    const bool hotArea = over(area);
    const float wheel = hotArea ? GetMouseWheelMove() : 0.f;
    if (wheel != 0.f && !menuOpen()) {
        if (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) {
            const Loc at = locate(mouse());
            const float screenY = mouse().y;
            beatH = std::clamp(beatH * (wheel > 0 ? 1.18f : 1.f / 1.18f), 1.5f, 400.f);
            build(gridR.width); builtBeatH = beatH;
            const Seg& s = S[(size_t)segAtBeat(at.beat)];
            scrollY = s.y0 + (float)(at.beat - s.b0) * beatH - (screenY - gridR.y);
        } else if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) {
            const float old = zoomX;
            zoomX = std::clamp(zoomX * (wheel > 0 ? 1.15f : 1.f / 1.15f), 1.0f, 12.f);
            panX *= zoomX / old;
            needBuild = true;
            if (zoomX <= 1.001f) panX = 0;
        } else if (IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT)) {
            const int step = wheel > 0 ? 2 : -2;
            pitchManual = true;
            if (pitchHi - pitchLo - 2 * step >= 12) { pitchLo = std::clamp(pitchLo + step, 0, 127); pitchHi = std::clamp(pitchHi - step, 0, 127); }
        } else scrollY -= wheel * 90.f;
    }
    // Follow the playhead.
    const double playBeat = d.secToBeat(G.player.positionSec());
    if (G.follow && G.player.playing() && drag == Drag::None) {
        const float py = beatToScreen(playBeat);
        if (py > gridR.y + gridR.height * 0.8f || py < gridR.y) {
            const Seg& s = S[(size_t)segAtBeat(playBeat)];
            scrollY = s.y0 + (float)(playBeat - s.b0) * beatH - gridR.height * 0.2f;
        }
    }
    scrollY = std::clamp(scrollY, 0.f, std::max(0.f, contentH - gridR.height * 0.5f));
    if (G.linkScroll && std::fabs(scrollY - scrollBefore) > 0.5f) { G.linkBeat = timelineTopBeat(); G.linkFrom = 1; }

    const Vector2 m = mouse();
    const Loc here = locate(m);
    const bool inGrid = over(gridR);
    if (inGrid) cursorBeat = here.beat;

    // ── Draw ─────────────────────────────────────────────────────────────────
    BeginScissorMode((int)gridR.x, (int)gridR.y, (int)gridR.width, (int)gridR.height);
    int first = -1, last = -1;
    for (int i = 0; i < (int)S.size(); ++i) {
        const Seg& s = S[(size_t)i];
        const float top = gridR.y + s.y0 - s.gap - s.header - scrollY, bot = beatYin(s, s.b1);
        if (bot < gridR.y || top > gridR.y + gridR.height) continue;
        if (first < 0) first = i;
        last = i;
    }
    const float viewBot = gridR.y + gridR.height;
    if (first >= 0) for (int i = first; i <= last; ++i) {
        const Seg& s = S[(size_t)i];
        if (i > 0 && (s.gap > 0 || s.header > 0)) drawGap(S[(size_t)i - 1], s);
        const float y0 = std::max(beatYin(s, s.b0), gridR.y), y1 = std::min(beatYin(s, s.b1), viewBot);
        if (y1 <= y0) continue;
        const double vis0 = s.b0 + std::max(0.f, gridR.y - beatYin(s, s.b0)) / beatH;
        const double vis1 = std::min(s.b1, s.b0 + (double)(viewBot - beatYin(s, s.b0)) / beatH);
        for (const Strip& st : s.strips) {
            const float x0 = stripLeft(s, st);
            if (x0 + s.unit < gridR.x || x0 > gridR.x + gridR.width) continue;
            DrawRectangleRec(Rectangle{ x0, y0, s.unit, y1 - y0 }, st.played ? T.strip : T.stripDim);
            if (st.branch || s.strips.size() > 1) {
                DrawLineEx(Vector2{ x0, y0 }, Vector2{ x0, y1 }, 1.6f, depthEdge(st.depth));
                DrawLineEx(Vector2{ x0 + s.unit, y0 }, Vector2{ x0 + s.unit, y1 }, 1.6f, depthEdge(st.depth));
            }
            drawStripGrid(s, st, y0, y1);
            if (G.showChords) drawChordsIn(s, st, vis0, vis1, y0, y1);
            drawNotesIn(s, st, vis0, vis1, playBeat);
        }
    }
    // End of the song
    {
        const float y = beatToScreen(d.endBeat);
        if (y < viewBot && y > gridR.y) DrawLineEx(Vector2{ gridR.x, y }, Vector2{ gridR.x + gridR.width, y }, 2.f, alpha(T.accent, 0.5f));
    }
    // Playhead
    if (playBeat > 0 || G.player.playing()) {
        const Seg& s = S[(size_t)segAtBeat(playBeat)];
        const float y = beatYin(s, playBeat);
        if (y >= gridR.y && y <= viewBot) DrawLineEx(Vector2{ gridR.x, y }, Vector2{ gridR.x + gridR.width, y }, 2.f, T.bad);
    }
    // Outside the time filter everything steps back.
    if (G.filterOn) {
        const float ya = beatToScreen(G.filterA), yb = beatToScreen(G.filterB);
        if (ya > gridR.y) DrawRectangleRec(Rectangle{ gridR.x, gridR.y, gridR.width, std::min(ya, gridR.y + gridR.height) - gridR.y }, rgb(10, 11, 13, 175));
        if (yb < gridR.y + gridR.height) { const float top2 = std::max(yb, gridR.y); DrawRectangleRec(Rectangle{ gridR.x, top2, gridR.width, gridR.y + gridR.height - top2 }, rgb(10, 11, 13, 175)); }
    }
    // What can be done to a selection, right where you are working.
    const int selNow = d.selectedCount();
    if (selNow > 0 && drag == Drag::None) {
        const Rectangle bar{ gridR.x + 8, gridR.y + 6, std::min(gridR.width - 16, 756.f), 30 };
        DrawRectangleRounded(bar, 0.12f, 4, rgb(38, 41, 48));
        DrawRectangleRoundedLinesEx(bar, 0.12f, 4, 1.f, T.line);
        text(std::to_string(selNow) + (selNow == 1 ? " note" : " notes"), bar.x + 10, bar.y + 7, 13, T.text, -1, true);
        float bx = bar.x + 76;
        const auto act = [&](float w, const char* label, const char* tip, const char* what) {
            const Rectangle r{ bx, bar.y + 4, w, 22 };
            if (button(r, label, false, T.accent, 12)) selectionAction(what);
            hoverTip(r, tip);
            bx += w + 3;
        };
        const auto gap = [&] { DrawLineEx(Vector2{ bx + 2, bar.y + 6 }, Vector2{ bx + 2, bar.y + 24 }, 1.f, T.line); bx += 7; };
        act(30, "-12", "Octave down", "pitch-12"); act(24, "-1", "Semitone down (Left)", "pitch-1"); act(24, "+1", "Semitone up (Right)", "pitch+1"); act(30, "+12", "Octave up", "pitch+12"); gap();
        act(42, "Earlier", "Earlier by the grid, or a quarter beat (Up)", "time-"); act(36, "Later", "Later (Down)", "time+"); gap();
        act(48, "Shorter", "Shorter (Ctrl+Up)", "shorter"); act(44, "Longer", "Longer (Ctrl+Down)", "longer"); gap();
        act(52, "Quantize", "Starts snap to the grid, or to 1/16", "quantize"); act(32, "Vel-", "Softer", "vel-"); act(32, "Vel+", "Louder", "vel+");
        { const Rectangle ar{ bx, bar.y + 4, 34, 22 }; if (button(ar, "Amp", false, T.accent, 12)) { snapshot(); G.modal = App::Modal::AmpEdit; } hoverTip(ar, "Amp override for these notes"); bx += 37; } act(58, "Duplicate", "A copy straight after", "duplicate"); gap();
        {
            const Rectangle r{ bx, bar.y + 4, 56, 22 };
            if (button(r, "Channel", false, T.accent, 12)) {
                std::vector<Item> items;
                for (int i = 0; i < (int)d.layers.size(); ++i) items.push_back(Item(d.layers[(size_t)i].name, [i] { snapshot(); G.doc.moveSelectedToLayer(i); G.activeLayer = i; changed(); }));
                openMenu(std::move(items), r.x, r.y + 22);
            }
            bx += 59;
        }
        act(44, "Delete", "Delete (Del)", "delete");
        if (over(bar)) block(bar);
    }
    // Where typing on the paper will land.
    if (G.paperCursorBeat >= 0.0) {
        const float yc = beatToScreen(G.paperCursorBeat);
        if (yc >= gridR.y && yc <= gridR.y + gridR.height) DrawLineEx(Vector2{ gridR.x, yc }, Vector2{ gridR.x + gridR.width, yc }, 1.5f, rgb(226, 170, 80));
    }
    if (drag == Drag::Box) {
        const Rectangle box{ std::min(dragStart.x, m.x), std::min(dragStart.y, m.y), std::fabs(m.x - dragStart.x), std::fabs(m.y - dragStart.y) };
        DrawRectangleRec(box, alpha(T.blue, 0.16f));
        DrawRectangleLinesEx(box, 1.f, T.blue);
    }
    if (first >= 0) for (int i = first; i <= last; ++i) drawChips(S[(size_t)i], gridR.y);
    if (d.noteCount() == 0) {
        text("Double-click anywhere to write a note", gridR.x + gridR.width * 0.5f, gridR.y + 90, 22, T.dim, 0);
        text("or File > Load MIDI", gridR.x + gridR.width * 0.5f, gridR.y + 122, 16, T.faint, 0);
    }
    EndScissorMode();

    DrawRectangleRec(Rectangle{ area.x, area.y, area.width, kKeys }, T.panel);
    {
        BeginScissorMode((int)gridR.x, (int)area.y, (int)gridR.width, (int)kKeys);
        const Loc topLoc = locate(Vector2{ gridR.x, gridR.y + 1 });
        drawKeys(S[(size_t)std::max(0, topLoc.seg)], area.y + 1);
        EndScissorMode();
        text("bar", area.x + kRuler - 11, area.y + 12, 13, T.faint, 1);
    }
    drawRuler(area);

    // ── Input ────────────────────────────────────────────────────────────────
    // The ruler moves the playhead.
    const Rectangle ruler{ area.x, gridR.y, kRuler, gridR.height };
    if (pressed(ruler)) { drag = Drag::Seek; consumeClick(); }
    if (drag == Drag::Seek) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) G.player.seek(d.beatToSec(locate(Vector2{ gridR.x, m.y }).beat));
        else drag = Drag::None;
    }
    hoverTip(ruler, "Click or drag: move the playhead");

    if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE) && inGrid) { drag = Drag::Pan; dragStart = m; }
    if (drag == Drag::Pan) {
        if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
            scrollY -= m.y - dragStart.y;
            if (zoomX > 1.f) panX += m.x - dragStart.x;
            dragStart = m;
        } else drag = Drag::None;
    }

    if (pressed(gridR) && drag == Drag::None) {
        const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) || IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        Note* hit = nullptr; Lane* lane = nullptr;
        if (here.ok) { lane = S[(size_t)here.seg].strips[(size_t)here.strip].lane; hit = noteAt(*lane, here.beat, here.pitch, 3.f); G.targetLane = lane->id; }
        const double now = GetTime();
        const bool dbl = now - lastClickTime < 0.32 && std::fabs(lastClickPos.x - m.x) < 5 && std::fabs(lastClickPos.y - m.y) < 5;
        lastClickTime = now; lastClickPos = m;
        if (hit) {
            const float yy0 = beatToScreen(hit->start), yy1 = beatToScreen(hit->end());
            const float edge = std::clamp((yy1 - yy0) * 0.3f, 2.f, 8.f);
            if (ctrl) hit->sel = !hit->sel;
            else if (!hit->sel) { d.clearSelection(); hit->sel = true; }
            if (hit->sel) {
                G.activeLayer = hit->layer;
                const Drag mode = m.y - yy0 < edge ? Drag::ResizeTop : yy1 - m.y < edge ? Drag::ResizeBottom : Drag::Move;
                beginDragNote(*hit, *lane, mode, here);
                previewNote(hit->layer, hit->pitch, true);
                previewPitch = hit->pitch; previewLayer = hit->layer;
            }
        } else if (here.ok && (G.pencil || dbl)) {
            addNoteAt(here, true);
        } else {
            drag = Drag::Box; dragStart = m; dragMoved = false;
        }
    }
    if (drag == Drag::Move || drag == Drag::ResizeTop || drag == Drag::ResizeBottom) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            const Loc l = locate(m);
            const bool moved = std::fabs(m.x - dragStart.x) + std::fabs(m.y - dragStart.y) > 2.f;
            if (moved && !dragMoved) {
                // The undo point is taken from the song as it was before this drag.
                if (!(drag == Drag::ResizeBottom && G.pencil)) snapshot();
                dragMoved = true;
            }
            if (dragMoved) {
                const double dBeat = (l.seg >= 0 ? l.beat : pressBeat) - pressBeat;
                if (drag == Drag::Move) {
                    double target = anchorStart + dBeat;
                    if (G.gridBeats > 0) target = snapBeat(target);
                    double delta = target - anchorStart;
                    for (const Origin& o : origins) delta = std::max(delta, -o.start);
                    const int pitchNow = l.ok ? l.pitch : pressPitch;
                    int dPitch = pitchNow - pressPitch;
                    if (G.snapScale) dPitch = snapPitch(anchorPitch + dPitch, anchorStart + delta) - anchorPitch;
                    for (const Origin& o : origins) { o.n->start = o.start + delta; o.n->pitch = (uint8_t)std::clamp(o.pitch + dPitch, 0, 127); }
                    if (l.ok) dropLane = S[(size_t)l.seg].strips[(size_t)l.strip].lane;
                    const int pv = std::clamp(anchorPitch + dPitch, 0, 127);
                    if (pv != previewPitch) {
                        if (previewPitch >= 0) previewNote(previewLayer, previewPitch, false);
                        previewNote(previewLayer, pv, true);
                        previewPitch = pv;
                    }
                } else if (drag == Drag::ResizeBottom) {
                    double endT = anchorStart + anchorLen + dBeat;
                    if (G.gridBeats > 0) endT = snapBeat(endT);
                    const double delta = endT - (anchorStart + anchorLen);
                    for (const Origin& o : origins) o.n->len = std::max(kMinLen, o.len + delta);
                } else {
                    double startT = anchorStart + dBeat;
                    if (G.gridBeats > 0) startT = snapBeat(startT);
                    const double delta = startT - anchorStart;
                    for (const Origin& o : origins) {
                        const double ns = std::clamp(o.start + delta, 0.0, o.start + o.len - kMinLen);
                        o.n->len = o.start + o.len - ns;
                        o.n->start = ns;
                    }
                }
            }
        } else finishDrag();
    }
    if (drag == Drag::Box) {
        if (std::fabs(m.x - dragStart.x) + std::fabs(m.y - dragStart.y) > 3.f) dragMoved = true;
        if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            const bool add = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) || IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            if (!add) d.clearSelection();
            if (dragMoved) {
                const Rectangle box{ std::min(dragStart.x, m.x), std::min(dragStart.y, m.y), std::fabs(m.x - dragStart.x), std::fabs(m.y - dragStart.y) };
                for (const Seg& s : S) {
                    if (beatYin(s, s.b1) < box.y || beatYin(s, s.b0) > box.y + box.height) continue;
                    for (const Strip& st : s.strips) {
                        const float x0 = stripLeft(s, st), pw = pitchWidth(s);
                        if (x0 > box.x + box.width || x0 + s.unit < box.x) continue;
                        for (Note& n : st.lane->notes) {
                            if (n.start >= s.b1 || n.end() <= s.b0 || !layerEditable(d, n.layer)) continue;
                            const float nx0 = x0 + (n.pitch - pitchLo) * pw, nx1 = nx0 + pw;
                            const float ny0 = beatYin(s, std::max(n.start, s.b0)), ny1 = beatYin(s, std::min(n.end(), s.b1));
                            if (nx1 >= box.x && nx0 <= box.x + box.width && ny1 >= box.y && ny0 <= box.y + box.height) n.sel = true;
                        }
                    }
                }
            }
            drag = Drag::None;
        }
    }

    // Context menus
    if (pressed(gridR, MOUSE_BUTTON_RIGHT) && drag == Drag::None) {
        std::vector<Item> items;
        Lane* lane = here.ok ? S[(size_t)here.seg].strips[(size_t)here.strip].lane : nullptr;
        Branch* br = here.ok ? S[(size_t)here.seg].strips[(size_t)here.strip].branch : nullptr;
        const int laneIndex = here.ok ? S[(size_t)here.seg].strips[(size_t)here.strip].laneIndex : -1;
        Note* hit = lane ? noteAt(*lane, here.beat, here.pitch, 3.f) : nullptr;
        if (hit && !hit->sel) { d.clearSelection(); hit->sel = true; }
        if (lane) G.targetLane = lane->id;
        const int selCount = d.selectedCount();
        if (selCount > 0) {
            for (Item& it : selectionMenu()) items.push_back(it);
            items.push_back(Item::sep());
        }
        const double beatHere = here.beat;
        if (selCount > 0) {
            if (hit && lane) { items.push_back(Item("To chord", chordMenu(lane, hit->id))); items.push_back(Item::sep()); }
            items.push_back(Item("Copy", [] { G.clipboard = G.doc.copySelected(); say("Copied " + std::to_string(G.clipboard.size()) + " notes"); }, "Ctrl+C"));
            items.push_back(Item("Cut", [] { G.clipboard = G.doc.copySelected(); snapshot(); G.doc.deleteSelected(); changed(); }, "Ctrl+X"));
            items.push_back(Item("Delete", [] { snapshot(); G.doc.deleteSelected(); changed(); }, "Del"));
            std::vector<Item> layersMenu;
            for (int i = 0; i < (int)d.layers.size(); ++i)
                layersMenu.push_back(Item(d.layers[(size_t)i].name, [i] { snapshot(); G.doc.moveSelectedToLayer(i); changed(); }));
            items.push_back(Item("Move to channel", std::move(layersMenu)));
            if (lane) {
                const int laneId = lane->id;
                items.push_back(Item::sep());
                items.push_back(Item("Make parallel (variants)", [laneId] {
                    snapshot();
                    if (Lane* l = G.doc.findLane(laneId)) { if (G.doc.makeParallel(*l) >= 0) { changed(); say("The selected notes are variant A. Write another version in B."); } }
                }, "P"));
            }
        }
        if (!G.clipboard.empty() && lane) {
            const int laneId = lane->id;
            items.push_back(Item("Paste here", [laneId, beatHere] {
                snapshot();
                if (Lane* l = G.doc.findLane(laneId)) { G.doc.pasteAt(*l, G.clipboard, beatHere); changed(); }
            }, "Ctrl+V"));
        }
        if (br && lane) {
            const int bid = br->id, li = laneIndex, laneId = lane->id;
            if (!items.empty()) items.push_back(Item::sep());
            items.push_back(Item("Listen to this variant", [bid, li] { if (Branch* b = G.doc.findBranch(bid)) { b->listenLane = li; ++G.version; G.dirty = true; } }));
            items.push_back(Item("Use it for .mid export", [bid, li] { snapshot(); if (Branch* b = G.doc.findBranch(bid)) { b->exportLane = li; changed(); } }));
            items.push_back(Item("Add a variant", [bid] { snapshot(); if (Branch* b = G.doc.findBranch(bid)) { G.doc.addVariant(*b); changed(); } }));
            items.push_back(Item("Duplicate this variant", [bid, li] { snapshot(); if (Branch* b = G.doc.findBranch(bid)) { G.doc.duplicateVariant(*b, li); changed(); } }));
            items.push_back(Item("Rename this variant", [laneId] { if (Lane* l = G.doc.findLane(laneId)) { G.modal = App::Modal::Rename; G.modalLane = laneId; G.modalText = l->name; } }));
            if (br->lanes.size() > 1) {
                std::vector<Item> into;
                for (int k = 0; k < (int)br->lanes.size(); ++k)
                    if (k != li) into.push_back(Item(br->lanes[(size_t)k].name, [bid, li, k] { snapshot(); G.doc.mergeVariant(bid, li, k); changed(); }));
                items.push_back(Item("Merge this variant into", std::move(into)));
            }
            items.push_back(Item("Remove this variant", [bid, li] { snapshot(); if (Branch* b = G.doc.findBranch(bid)) { G.doc.removeVariant(*b, li); changed(); } }, "", br->lanes.size() > 1));
            items.push_back(Item("Keep only this one (close the lens)", [bid, li] { snapshot(); G.doc.collapseBranch(bid, li); changed(); }));
            items.push_back(Item(G.foldedBranches.count(bid) ? "Show all variants" : "Fold to the playing variant", [bid] {
                if (G.foldedBranches.count(bid)) G.foldedBranches.erase(bid); else G.foldedBranches.insert(bid);
            }));
        }
        if (here.seg >= 0) {
            if (!items.empty()) items.push_back(Item::sep());
            const double at = std::floor(beatHere);
            if (lane) {
                const int laneId = lane->id;
                const int barNo = d.barAt(beatHere);
                items.push_back(Item("New parallel block on this bar", [laneId, barNo] {
                    snapshot();
                    const Bar b = G.doc.bars()[(size_t)barNo];
                    if (Lane* l = G.doc.findLane(laneId)) { G.doc.addEmptyBlock(*l, b.start, b.start + b.beats); changed(); say("Two empty variants on this bar. Write in them, or add more."); }
                }));
            }
            items.push_back(Item("Insert 1 bar of time here", [at] {
                snapshot();
                const int bar = G.doc.barAt(at);
                G.doc.insertTime(at, G.doc.bars()[(size_t)bar].beats);
                changed();
            }));
            items.push_back(Item("Play from here", [beatHere] { G.player.seek(G.doc.beatToSec(beatHere)); requestPlay(); }));
        }
        if (!items.empty()) openMenu(std::move(items), m.x, m.y);
        consumeClick();
    }

    // Hover help on a note
    if (inGrid && drag == Drag::None && here.ok && !menuOpen()) {
        Lane* lane = S[(size_t)here.seg].strips[(size_t)here.strip].lane;
        if (Note* n = noteAt(*lane, here.beat, here.pitch, 3.f)) {
            const float yy0 = beatToScreen(n->start), yy1 = beatToScreen(n->end());
            const float edge = std::clamp((yy1 - yy0) * 0.3f, 2.f, 8.f);
            if (m.y - yy0 < edge || yy1 - m.y < edge) SetMouseCursor(MOUSE_CURSOR_RESIZE_NS); else SetMouseCursor(MOUSE_CURSOR_RESIZE_ALL);
            const Layer& l = d.layers[n->layer];
            char b[160];
            const int bar = d.barAt(n->start);
            std::snprintf(b, sizeof(b), "%s   %s\nbar %d, beat %.2f   length %.2f   velocity %d", pitchText(n->pitch).c_str(), l.name.c_str(), bar + 1, n->start - d.bars()[(size_t)bar].start + 1.0, n->len, n->vel);
            std::string tip = b;
            if (n->amp != 1.0f) tip += "\namp " + std::to_string((int)std::lround(n->amp * 100.f)) + "%, plays at " + std::to_string(n->playVel());
            if (!d.homes.empty()) tip += "\ndegree " + tonal::degreeLabel(n->pitch % 12, currentScaleAt(n->start)) + " of " + currentScaleAt(n->start).name();
            tooltip(tip);
        } else SetMouseCursor(G.pencil ? MOUSE_CURSOR_CROSSHAIR : MOUSE_CURSOR_DEFAULT);
    } else if (!inGrid && drag == Drag::None) SetMouseCursor(MOUSE_CURSOR_DEFAULT);
}
