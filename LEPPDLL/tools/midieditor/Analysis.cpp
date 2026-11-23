// Analysis.cpp -- the P, T, U, E screen. First you say which scales the song lives
// around (the homes); everything is measured against those. Never two scales on one
// axis: each home gets its own row. With two or more homes you can also draw the felt
// mood you want and have chords written to match (composing backwards, THEORY 5).
// The emotion words stay out of it: no listening study exists, so this shows
// measurements and you judge them.
#include "App.h"
#include "Os.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

using namespace ui;
using namespace med;

namespace {
std::vector<Frame> frames;
uint64_t builtVersion = 0;
double lastBuild = 0;
int focus = -1;                 // -1 all channels, -2 the paper's channel per bar, else one channel
int tab = 0;                    // 0 timeline, 1 clock, 2 map
int clockHome = 0, clockSize = 3;
float panelScroll = 0;
size_t homesKey = 0;

// Drawn felt mood M*: tenths of a second -> value.
std::map<int, float> drawn;
bool drawMode = false, drawing = false;
int lastDrawKey = -1;
float lastDrawVal = 0;
int stepKind = 0;               // 0 bar, 1 half bar, 2 beat
bool useStretch = true, useRhythm = false;

Color homeColor(int k) {
    static const Color c[6] = { T.blue, rgb(224, 92, 92), T.good, rgb(226, 170, 80), rgb(170, 130, 235), rgb(90, 200, 205) };
    return c[k % 6];
}
size_t makeKey() {
    size_t key = G.doc.homes.size();
    for (const tonal::Home& h : G.doc.homes) key = key * 131 + (size_t)(h.scale.root * 16 + h.scale.type) + (size_t)std::lround((h.feeling + 1.0) * 50);
    return key * 131 + (size_t)std::lround(G.doc.params.s * 1000) + (size_t)std::lround(G.doc.params.lambda * 100) * 7 + (size_t)std::lround(G.doc.params.tau * 1000) * 13 + (size_t)(focus + 2);
}
bool rebuildIfNeeded() {
    const size_t key = makeKey();
    if ((builtVersion != G.version || homesKey != key) && GetTime() - lastBuild > 0.15 && !dragging()) {
        frames = analyze(G.doc, false, focus);
        builtVersion = G.version; homesKey = key; lastBuild = GetTime();
        return true;
    }
    return false;
}
const Frame* frameAt(double sec) {
    if (frames.empty()) return nullptr;
    auto it = std::upper_bound(frames.begin(), frames.end(), sec, [](double v, const Frame& f) { return v < f.sec; });
    if (it != frames.begin()) --it;
    return &*it;
}
// The exact curve inside a chord: b(t) = P + (b0 - P) e^(-t/tau).
double feltPull(const Frame& f, size_t k, double sec) {
    if (f.b0.empty()) return 0.0;
    if (f.P.empty()) return f.b0[k];
    return f.P[k] + (f.b0[k] - f.P[k]) * std::exp(-std::max(0.0, sec - f.sec) / G.doc.params.tau);
}
double feltMood(const Frame& f, double sec) {
    double m = 0;
    const bool single = G.doc.homes.size() == 1;   // one scale: the curve is felt tension
    for (size_t k = 0; k < f.b0.size() && k < G.doc.homes.size(); ++k) m += feltPull(f, k, sec) * (single ? 1.0 : G.doc.homes[k].feeling);
    return m;
}

std::vector<Item> rootMenu(int k) {
    std::vector<Item> items;
    for (int r = 0; r < 12; ++r) items.push_back(Item(tonal::pcName(r), [k, r] { G.doc.homes[(size_t)k].scale.root = r; G.dirty = true; }, "", true, G.doc.homes[(size_t)k].scale.root == r));
    return items;
}
std::vector<Item> typeMenu(int k) {
    std::vector<Item> items;
    for (int t = 0; t < tonal::kScaleTypes; ++t) items.push_back(Item(tonal::scaleTypeLong(t), [k, t] { G.doc.homes[(size_t)k].scale.type = t; G.dirty = true; }, "", true, G.doc.homes[(size_t)k].scale.type == t));
    return items;
}
std::string focusName() {
    if (focus == -2) return "Paper's channel, bar by bar";
    if (focus >= 0 && focus < (int)G.doc.layers.size()) return G.doc.layers[(size_t)focus].name;
    return "All channels";
}
std::vector<Item> focusMenu() {
    std::vector<Item> items;
    items.push_back(Item("All channels (analysis only)", [] { focus = -1; }, "", true, focus == -1));
    items.push_back(Item("Paper's channel, bar by bar", [] { focus = -2; }, "", true, focus == -2));
    items.push_back(Item::sep());
    for (int i = 0; i < (int)G.doc.layers.size(); ++i)
        if (!G.doc.layers[(size_t)i].drum) items.push_back(Item(G.doc.layers[(size_t)i].name, [i] { focus = i; }, "", true, focus == i));
    return items;
}
// What the notes lean toward: time spent on each scale's notes, tonic chord counted extra.
std::vector<Item> suggestions() {
    double w[12] = {};
    std::vector<const Note*> notes; G.doc.collectPlayed(notes);
    for (const Note* n : notes) if (n->layer < G.doc.layers.size() && !G.doc.layers[n->layer].drum) w[n->pitch % 12] += n->len;
    struct S { tonal::Scale sc; double score; };
    std::vector<S> all;
    for (int r = 0; r < 12; ++r) for (int t = 0; t < tonal::kScaleTypes; ++t) {
        const tonal::Scale sc{ r, t };
        double in = 0, tot = 0;
        for (int p = 0; p < 12; ++p) { tot += w[p]; if (sc.contains(p)) in += w[p]; }
        const double tonic = w[sc.degree(0)] + 0.6 * w[sc.degree(4)] + 0.6 * w[sc.degree(2)];
        all.push_back({ sc, tot > 0 ? in / tot + 0.5 * tonic / tot - (t > tonal::MM ? 0.02 : 0.0) : 0 });
    }
    std::sort(all.begin(), all.end(), [](const S& a, const S& b) { return a.score > b.score; });
    std::vector<Item> items;
    for (size_t i = 0; i < 8 && i < all.size(); ++i) {
        const tonal::Scale sc = all[i].sc;
        char label[80]; std::snprintf(label, sizeof(label), "%s %s", tonal::pcName(sc.root), tonal::scaleTypeLong(sc.type));
        items.push_back(Item(label, [sc] { G.doc.homes.push_back({ sc, G.doc.homes.empty() ? -1.0 : 1.0 }); G.dirty = true; }));
    }
    return items;
}

// ── Plots: one sample per pixel, so a long song costs no more than a short one ─
struct View { double sec1; };
float yIn(Rectangle r, double v, double lo, double hi) { return r.y + r.height - 2 - (float)((std::clamp(v, lo, hi) - lo) / (hi - lo)) * (r.height - 4); }
void plotFrame(Rectangle r, const std::string& name, Color c, bool zero, double lo, double hi) {
    DrawRectangleRec(r, rgb(20, 21, 25));
    DrawLineEx(Vector2{ r.x, r.y + r.height }, Vector2{ r.x + r.width, r.y + r.height }, 1.f, T.line);
    if (zero) DrawLineEx(Vector2{ r.x, yIn(r, 0, lo, hi) }, Vector2{ r.x + r.width, yIn(r, 0, lo, hi) }, 1.f, rgb(58, 60, 68));
    (void)name; (void)c;
}
void plotName(Rectangle r, const std::string& name, Color c) {
    DrawRectangleRec(Rectangle{ r.x + 2, r.y + 1, textWidth(name, 12) + 8, 15 }, rgb(20, 21, 25, 215));
    text(name, r.x + 6, r.y + 1, 12, c);
}
// A value that holds for the whole chord: drawn as steps, every short chord still visible.
void stepCurve(Rectangle r, double lo, double hi, double sec1, Color col, float thick, const std::function<double(const Frame&)>& value) {
    if (frames.empty()) return;
    size_t i = 0; bool have = false; float prevY = 0;
    for (float px = 0; px < r.width; px += 1.f) {
        const double t0 = px / r.width * sec1, t1 = (px + 1.f) / r.width * sec1;
        while (i + 1 < frames.size() && frames[i + 1].sec <= t0) ++i;
        if (frames[i].sec > t1 || t0 > frames.back().sec + frames.back().dt) { have = false; continue; }
        double a = 1e9, b = -1e9; bool any = false; double lastV = 0;
        for (size_t j = i; j < frames.size() && frames[j].sec < t1; ++j) {
            if (frames[j].P.empty()) continue;
            const double v = value(frames[j]); a = std::min(a, v); b = std::max(b, v); lastV = v; any = true;
        }
        if (!any) { have = false; continue; }
        const float x = r.x + px, ya = yIn(r, a, lo, hi), yb = yIn(r, b, lo, hi), yl = yIn(r, lastV, lo, hi);
        if (have) DrawLineEx(Vector2{ x, prevY }, Vector2{ x, yl }, thick, col);
        if (ya != yb) DrawLineEx(Vector2{ x, ya }, Vector2{ x, yb }, thick, col);
        if (px + 1.f < r.width) DrawLineEx(Vector2{ x, yl }, Vector2{ x + 1.f, yl }, thick, col);
        prevY = yl; have = true;
    }
}
// The ear's memory: the exact exponential between chords.
void feltCurve(Rectangle r, double lo, double hi, double sec1, Color col, float thick, const std::function<double(const Frame&, double)>& value) {
    if (frames.empty()) return;
    size_t i = 0; bool have = false; Vector2 prev{};
    const double end = frames.back().sec + frames.back().dt;
    for (float px = 0; px <= r.width; px += 1.f) {
        const double t = px / r.width * sec1;
        if (t > end) break;
        while (i + 1 < frames.size() && frames[i + 1].sec <= t) ++i;
        if (t < frames[i].sec || frames[i].b0.empty()) { have = false; continue; }
        const Vector2 p{ r.x + px, yIn(r, value(frames[i], t), lo, hi) };
        if (have) DrawLineEx(prev, p, thick, col);
        prev = p; have = true;
    }
}

// ── Writing the drawn curve as chords ────────────────────────────────────────
double targetAt(double sec) {
    if (drawn.empty()) return 0;
    const int key = (int)std::lround(sec * 10.0);
    auto hi = drawn.lower_bound(key);
    if (hi == drawn.begin()) return hi->second;
    if (hi == drawn.end()) return std::prev(hi)->second;
    auto lo = std::prev(hi);
    return lo->second + (hi->second - lo->second) * (double)(key - lo->first) / (double)(hi->first - lo->first);
}
void writeChords() {
    Doc& d = G.doc;
    if (drawn.empty() || d.homes.empty() || focus == -1) return;
    const auto layerAt = [&](double beat) { return focus >= 0 ? focus : d.writeLayerAt(beat); };
    const double beatA = d.secToBeat(drawn.begin()->first / 10.0), beatZ = d.secToBeat(drawn.rbegin()->first / 10.0);
    const Bar firstBar = d.bars()[(size_t)d.barAt(beatA)];
    const double step = stepKind == 0 ? firstBar.beats : stepKind == 1 ? firstBar.beats * 0.5 : 1.0;
    const double start = firstBar.start + std::floor((beatA - firstBar.start) / step + 1e-6) * step;
    std::vector<double> edges;
    for (double b = start; b < beatZ - 1e-6 || edges.size() < 2; b += step) edges.push_back(b);
    edges.push_back(edges.back() + step);
    while (edges.size() > 2 && edges.back() - beatZ >= step - 1e-6) edges.pop_back();
    const size_t n = edges.size() - 1;

    // What the song should feel like at each step, in real durations.
    std::vector<double> targets(n), dts(n);
    std::vector<tonal::Mask> bg(n, 0);
    for (size_t i = 0; i < n; ++i) {
        const double s0 = d.beatToSec(edges[i]), s1 = d.beatToSec(edges[i + 1]);
        dts[i] = s1 - s0;
        double sum = 0; for (int k = 0; k < 8; ++k) sum += targetAt(s0 + (s1 - s0) * (k + 0.5) / 8.0);
        targets[i] = sum / 8.0;
    }
    // The graph measures only the channel in focus, so the chords are judged the same way.
    // The chords on offer: the plain romans of every home.
    std::vector<tonal::Mask> vocab; std::vector<int> roots; std::set<tonal::Mask> seen;
    for (const tonal::Home& h : d.homes) for (const tonal::PlainRoman& r : tonal::plainRomans(h.scale))
        if (seen.insert(r.pcs).second) { vocab.push_back(r.pcs); roots.push_back(h.scale.degree(r.degree)); }
    // The ear arrives with what it already believes.
    const std::vector<Frame> now = analyze(d, false, focus);
    std::vector<double> b0;
    const double startSec = d.beatToSec(start);
    for (const Frame& f : now) { if (f.sec + f.dt <= startSec + 1e-6 && !f.b.empty()) b0 = f.b; else if (f.sec < startSec && !f.b0.empty() && f.sec + f.dt > startSec) { b0.clear(); for (size_t k = 0; k < f.b0.size(); ++k) b0.push_back(f.P.empty() ? f.b0[k] : f.P[k] + (f.b0[k] - f.P[k]) * std::exp(-(startSec - f.sec) / d.params.tau)); } }

    const tonal::Homes homes(d.homes, d.params);
    const tonal::Composed c = tonal::compose(homes, vocab, targets, dts, &bg, b0.empty() ? nullptr : &b0);
    if (c.picks.size() != n) return;
    // Then the durations: the order stays, the time between the edges moves.
    double finalJ = c.cost;
    bool stretched = false;
    if (useStretch && n > 1) {
        std::vector<double> times; for (double b : edges) times.push_back(d.beatToSec(b));
        std::vector<tonal::Mask> chosen; for (int pick : c.picks) chosen.push_back(vocab[(size_t)pick]);
        const double quantum = (times[1] - times[0]) / 4.0;
        const std::function<double(double)> tgt = [](double t) { return targetAt(t); };
        std::vector<tonal::Emotion> em; for (tonal::Mask m : chosen) em.push_back(homes.describe(m));
        const std::vector<double> firstTimes = times;
        const double was = tonal::feltError(em, times, homes.homes, homes.par.tau, tgt, b0.empty() ? nullptr : &b0);
        finalJ = tonal::stretchDurations(homes, chosen, times, tgt, b0.empty() ? nullptr : &b0, quantum);
        stretched = finalJ < was - 1e-9;
        if (stretched) for (size_t i = 1; i < n; ++i) edges[i] = d.secToBeat(times[i]);
    }

    snapshot();
    std::map<int, double> prevMeans;
    std::set<int> wroteOn;
    size_t wrote = 0;
    std::string romans;
    for (size_t i = 0; i < n; ++i) {
        const int layer = layerAt(edges[i]);
        if (layer < 0 || layer >= (int)d.layers.size() || d.layers[(size_t)layer].drum) continue;
        const int base = (d.layers[(size_t)layer].baseOctave + 1) * 12;
        if (!prevMeans.count(layer)) prevMeans[layer] = base + 7;
        double& prevMean = prevMeans[layer];
        Lane& lane = *d.playedLaneAt(edges[i]);
        // Only this channel's notes are replaced; beyond the song's end it simply adds.
        for (Note& nt : lane.notes)
            if ((int)nt.layer == layer && nt.start < edges[i] && nt.end() > edges[i]) nt.len = edges[i] - nt.start;
        lane.notes.erase(std::remove_if(lane.notes.begin(), lane.notes.end(), [&](const Note& nt) {
            return (int)nt.layer == layer && nt.start >= edges[i] - 1e-6 && nt.start < edges[i + 1] - 1e-6; }), lane.notes.end());
        const int pick = c.picks[i];
        const int root = roots[(size_t)pick];
        std::vector<int> pitches;
        for (int p = 0; p < 12; ++p) if ((vocab[(size_t)pick] >> p) & 1) pitches.push_back(base + root + ((p - root + 12) % 12));
        // Stay near the chord before: the nearest octave, no leaps across the keyboard.
        double mean = 0; for (int p : pitches) mean += p; mean /= (double)pitches.size();
        const int shift = (int)std::lround((prevMean - mean) / 12.0) * 12;
        // Rhythm: hits per bar = 2^clip(round((U - .85)/.38), 0, 3). Unrest gets louder in time;
        // the same notes struck again are the same chord, so felt mood does not move.
        const double chordLen = edges[i + 1] - edges[i];
        const double barLen = d.bars()[(size_t)d.barAt(edges[i])].beats;
        const double U = homes.describe((tonal::Mask)vocab[(size_t)pick]).U;
        const double hit = useRhythm ? barLen / tonal::hitsPerBar(U) : chordLen;
        const int hits = std::max(1, (int)std::floor(chordLen / hit + 1e-6));
        for (int k = 0; k < hits; ++k) {
            const double at = edges[i] + k * hit, len = k + 1 == hits ? edges[i + 1] - at : hit;
            for (int p : pitches) d.addNote(lane, std::clamp(p + shift, 0, 127), layer, at, len, k == 0 ? 92 : 78);
        }
        prevMean = mean + shift;
        wroteOn.insert(layer); ++wrote;
        if (wrote <= 10) { if (!romans.empty()) romans += " "; romans += tonal::romanOf(vocab[(size_t)pick], d.homes[0].scale); }
    }
    changed();
    char b[160]; std::snprintf(b, sizeof(b), "Wrote %zu chords on %s. J = %.3f%s.  ", wrote, wroteOn.size() == 1 ? d.layers[(size_t)*wroteOn.begin()].name.c_str() : "the paper's channels", finalJ, stretched ? " after stretching" : "");
    say(b + romans + (wrote > 10 ? " .." : ""), 12.0);
}

// ── Cached graphs: their tables take milliseconds and only change with the song ─
struct ClockCache { size_t key = 0; uint64_t version = 0; tonal::ClockRings rings; std::vector<tonal::PlainRoman> plain; std::vector<double> plainT; struct Pt { double angle, t; tonal::Mask m; std::string roman; }; std::vector<Pt> played; std::set<tonal::Mask> playedSet; double lo = 0, med = 0, mean = 0, hi = 0; } clockC;
struct MapCache { size_t key = 0; uint64_t version = 0; struct Pt { double x, y; float size; std::string tip; }; std::vector<Pt> pts; tonal::Homes homes; } mapC;

void buildClock(const tonal::Scale& sc) {
    const size_t key = homesKey * 31 + (size_t)clockHome * 7 + (size_t)clockSize;
    if (clockC.key == key && clockC.version == builtVersion) return;
    clockC.key = key; clockC.version = builtVersion;
    const tonal::Tension T1(tonal::makeProfile(sc, false));
    clockC.rings = tonal::clockRings(sc, 3);
    clockC.plain = tonal::plainRomans(sc);
    std::sort(clockC.plain.begin(), clockC.plain.end(), [](const tonal::PlainRoman& a, const tonal::PlainRoman& b) { return tonal::clockAngle(a.degree, a.minor) < tonal::clockAngle(b.degree, b.minor); });
    clockC.plainT.clear(); for (const auto& p : clockC.plain) clockC.plainT.push_back(T1(p.pcs));
    clockC.playedSet.clear(); clockC.played.clear();
    for (const Frame& f : frames) {
        const int cnt = tonal::countBits(f.pcs);
        if ((clockSize == 3 && cnt == 3) || (clockSize == 2 && (cnt == 3 || cnt == 2)) || (clockSize == 1 && cnt >= 1)) clockC.playedSet.insert(f.pcs);
    }
    std::vector<double> ts;
    for (tonal::Mask m : clockC.playedSet) {
        const tonal::PlainRoman* best = &clockC.plain[0]; int bc = -1;
        for (const auto& p : clockC.plain) { const int co = tonal::countBits((tonal::Mask)(m & p.pcs)) * 2 - (p.pcs == m ? 0 : 1); if (co > bc) { bc = co; best = &p; } }
        const double t = T1(m); ts.push_back(t);
        clockC.played.push_back({ tonal::clockAngle(best->degree, best->minor), t, m, tonal::romanOf(m, sc) });
    }
    std::sort(clockC.played.begin(), clockC.played.end(), [](const ClockCache::Pt& a, const ClockCache::Pt& b) { return a.angle != b.angle ? a.angle < b.angle : a.t < b.t; });
    if (!ts.empty()) {
        std::sort(ts.begin(), ts.end());
        double sum = 0; for (double t : ts) sum += t;
        const size_t n = ts.size();
        clockC.lo = ts.front(); clockC.hi = ts.back(); clockC.mean = sum / (double)n;
        clockC.med = n % 2 ? ts[n / 2] : (ts[n / 2 - 1] + ts[n / 2]) * 0.5;
    }
}
const double kD = 0.736, kRb = 0.07;
bool chordIsMajor(tonal::Mask m, const tonal::Scale& sc) {
    int bestRoot = sc.root, bc = -1; bool major = false;
    for (const auto& p : tonal::plainRomans(sc)) { const int co = tonal::countBits((tonal::Mask)(m & p.pcs)); if (co > bc) { bc = co; bestRoot = sc.degree(p.degree); major = !p.minor; } }
    (void)bestRoot; return major;
}
void buildMap() {
    if (mapC.key == homesKey && mapC.version == builtVersion) return;
    mapC.key = homesKey; mapC.version = builtVersion;
    const Doc& d = G.doc;
    mapC.homes = tonal::Homes({ d.homes[0], d.homes[1] }, d.params);
    mapC.pts.clear();
    std::map<tonal::Mask, double> seen;
    for (const Frame& f : frames) if (f.pcs && tonal::countBits(f.pcs) >= 2) seen[f.pcs] += f.dt;
    for (const auto& kv : seen) {
        const tonal::Emotion e = mapC.homes.describe(kv.first);
        const tonal::MapXY xy = tonal::mapXY(e.T[0], e.T[1], chordIsMajor(kv.first, d.homes[0].scale), kD, 0.0, kRb);
        char b[140];
        std::snprintf(b, sizeof(b), "%s  |  %s\nT %.2f, %.2f   pull %.0f%%   heard %.1f s", tonal::romanOf(kv.first, d.homes[0].scale).c_str(), tonal::romanOf(kv.first, d.homes[1].scale).c_str(), e.T[0], e.T[1], e.P[0] * 100, kv.second);
        mapC.pts.push_back({ xy.x, xy.y, 2.5f + std::min(6.f, std::sqrt((float)kv.second) * 1.5f), b });
    }
}
} // namespace

void drawAnalysis(Rectangle area) {
    Doc& d = G.doc;
    DrawRectangleRec(area, T.panel);
    DrawLineEx(Vector2{ area.x, area.y }, Vector2{ area.x, area.y + area.height }, 1.f, T.line);
    if (focus >= (int)d.layers.size()) focus = -1;
    rebuildIfNeeded();
    const float x0 = area.x + 12, w = area.width - 24;
    float y = area.y + 8;
    text("Pull, tension, unrest, emotion", x0, y, 15, T.text, -1, true);
    text("Analysing: " + focusName(), x0 + w, y + 1, 13, focus == -1 ? T.dim : T.blue, 1, true);
    y += 26;

    // ── Homes ────────────────────────────────────────────────────────────────
    for (int k = 0; k < (int)d.homes.size(); ++k) {
        tonal::Home& h = d.homes[(size_t)k];
        DrawRectangleRec(Rectangle{ x0, y + 3, 3, 18 }, homeColor(k));
        if (button(Rectangle{ x0 + 8, y, 44, 24 }, tonal::pcName(h.scale.root), false, T.accent, 13)) openMenu(rootMenu(k), x0 + 8, y + 24);
        if (button(Rectangle{ x0 + 56, y, 132, 24 }, tonal::scaleTypeLong(h.scale.type), false, T.accent, 13)) openMenu(typeMenu(k), x0 + 56, y + 24);
        if (d.homes.size() > 1) {
            float v = (float)h.feeling;
            char vb[32]; std::snprintf(vb, sizeof(vb), "v = %+.2f", v);
            text(vb, x0 + 196, y + 4, 13, T.dim);
            if (slider(2000 + k, Rectangle{ x0 + 260, y + 3, std::max(40.f, w - 260 - 34), 18 }, v, -1.f, 1.f)) { h.feeling = v; G.dirty = true; }
            hoverTip(Rectangle{ x0 + 196, y, 60, 24 }, "This home's feeling value. Mood M = sum P v. Yours to set.");
        } else text("One scale: scale view. E is felt tension, not mood.", x0 + 196, y + 4, 12.5f, T.dim);
        if (button(Rectangle{ x0 + w - 24, y, 24, 24 }, "\xC3\x97", false, T.accent, 14)) { d.homes.erase(d.homes.begin() + k); G.dirty = true; drawMode = false; break; }
        y += 28;
    }
    if (button(Rectangle{ x0, y, 100, 24 }, "Add scale", false, T.accent, 13)) { d.homes.push_back({ tonal::Scale{ 0, tonal::Maj }, d.homes.empty() ? -1.0 : 1.0 }); G.dirty = true; }
    if (button(Rectangle{ x0 + 104, y, 92, 24 }, "Suggest", false, T.accent, 13)) openMenu(suggestions(), x0 + 104, y + 24);
    hoverTip(Rectangle{ x0 + 104, y, 92, 24 }, "Scales whose notes this song spends the most time on. A hint, you decide.");
    if (button(Rectangle{ x0 + 200, y, 190, 24 }, "Channel: " + focusName(), focus != -1, T.accent, 13)) openMenu(focusMenu(), x0 + 200, y + 24);
    hoverTip(Rectangle{ x0 + 200, y, 190, 24 }, "What the graphs listen to. One channel, or the paper's channel per bar, unlocks drawing E.");
    y += 32;
    if (d.homes.empty()) {
        text("Choose the scale or scales you work around.", x0, y + 16, 15, T.text);
        text("One scale gives the tension clock. Two give the map and let you draw E.", x0, y + 40, 13, T.dim);
        return;
    }
    {
        float s = (float)d.params.s, lam = (float)d.params.lambda, tau = (float)d.params.tau;
        const float third = (w - 12) / 3;
        char b[48];
        const bool many = d.homes.size() > 1;   // with one home there is no pull and no indecision
        if (many) std::snprintf(b, sizeof(b), "s = %.2f  sharpness of pull", s), text(b, x0, y - 1, 12, T.dim);
        if (many && slider(2100, Rectangle{ x0, y + 13, third - 6, 12 }, s, 0.04f, 0.5f)) { d.params.s = s; G.dirty = true; }
        std::snprintf(b, sizeof(b), "\xCE\xBB = %.2f  weight of H in U", lam); if (many) text(b, x0 + third + 6, y - 1, 12, T.dim);
        if (many && slider(2101, Rectangle{ x0 + third + 6, y + 13, third - 6, 12 }, lam, 0.f, 2.f)) { d.params.lambda = lam; G.dirty = true; }
        std::snprintf(b, sizeof(b), "\xCF\x84 = %.2f s  keeps %.0f%% a second", tau, std::exp(-1.0 / tau) * 100.0); text(b, x0 + 2 * third + 12, y - 1, 12, T.dim);
        if (slider(2102, Rectangle{ x0 + 2 * third + 12, y + 13, third - 6, 12 }, tau, 0.1f, 4.f)) { d.params.tau = tau; G.dirty = true; }
        y += 30;
    }
    const char* tabs[3] = { "E timeline", "Tension clock", "Two-home map" };
    for (int i = 0; i < 3; ++i) if (button(Rectangle{ x0 + i * 112.f, y, 108, 24 }, tabs[i], tab == i, T.accent, 13)) tab = i;
    y += 30;
    if (button(Rectangle{ x0 + w - 92, y, 92, 24 }, "Save image", false, T.accent, 12.5f)) {
        std::string nm = (d.title.empty() ? std::string("song") : d.title) + "_" + (tab == 0 ? "E_timeline" : tab == 1 ? "tension_clock" : "two_home_map") + ".png";
        const std::string p = os::saveFile(nm, "PNG image (*.png)\0*.png\0", "png", "Save this graph");
        if (!p.empty()) G.graphImagePath = p;
    }
    hoverTip(Rectangle{ x0 + w - 92, y, 92, 24 }, "Stores this graph as a PNG, at screen size");
    const Rectangle body{ x0, y, w, area.y + area.height - y - 10 };
    G.graphRect = Rectangle{ body.x, body.y, body.width, body.height };
    const double playSec = G.player.positionSec();
    const double tau = d.params.tau;

    if (tab == 0) {
        const int n = (int)d.homes.size();
        // Draw tools: only with more than one home is there anything for E to move between.
        float top = body.y;
        const bool canRender = focus != -1;
        if (!canRender) drawMode = false;
        static int lastModeN = 0;
        if ((n == 1) != (lastModeN == 1)) drawn.clear();   // mood and tension are different axes
        lastModeN = n;
        const double eLo = n == 1 ? 0.0 : -1.0, eHi = n == 1 ? 1.6 : 1.0;
        if (!canRender) {
            DrawRectangleRounded(Rectangle{ body.x, top, 78, 24 }, 0.12f, 4, T.panel2);
            textFit("Draw E", Rectangle{ body.x, top, 78, 24 }, 13, T.faint, 0);
            text("Choose one channel above to draw E and write chords.", body.x + 88, top + 4, 12, T.dim);
            top += 30;
        } else {
            if (button(Rectangle{ body.x, top, 78, 24 }, "Draw E", drawMode, T.accent, 13)) drawMode = !drawMode;
            hoverTip(Rectangle{ body.x, top, 78, 24 }, "Draw the felt mood you want on the E graph, over the song or past its end.");
            if (drawMode) {
                const char* steps[3] = { "Bar", "1/2 bar", "Beat" };
                text("per chord", body.x + 88, top + 4, 12, T.dim);
                for (int i = 0; i < 3; ++i) if (button(Rectangle{ body.x + 146 + i * 58.f, top, 54, 24 }, steps[i], stepKind == i, T.accent, 12)) stepKind = i;
                if (button(Rectangle{ body.x + 330, top, 96, 24 }, "Write chords", !drawn.empty(), T.good, 13) && !drawn.empty()) writeChords();
                hoverTip(Rectangle{ body.x + 330, top, 96, 24 }, "Replaces only the channel in focus in the drawn range. Past the song's end it just adds chords.");
                if (button(Rectangle{ body.x + 430, top, 54, 24 }, "Clear", false, T.accent, 12)) drawn.clear();
                if (button(Rectangle{ body.x + 488, top, 62, 24 }, "Stretch", useStretch, T.accent, 12)) useStretch = !useStretch;
                hoverTip(Rectangle{ body.x + 488, top, 62, 24 }, "Moves chord lengths to fit the curve better: durations act through e^(-dt/\xCF\x84). Order stays.");
                if (button(Rectangle{ body.x + 554, top, 62, 24 }, "Rhythm", useRhythm, T.accent, 12)) useRhythm = !useRhythm;
                hoverTip(Rectangle{ body.x + 554, top, 62, 24 }, "Hits per bar = 2^clip(round((U - .85)/.38), 0, 3). Amplifies unrest; does not change felt mood.");
            }
            top += 30;
        }
        if (frames.empty() && !drawMode) { text("No notes to measure yet.", body.x, top + 8, 15, T.dim); return; }

        const double songEnd = frames.empty() ? 0.0 : frames.back().sec + frames.back().dt;
        const double drawnEnd = drawn.empty() ? 0.0 : drawn.rbegin()->first / 10.0;
        // The axis holds still under the pen: it only rescales when the mouse is let go.
        static double heldTotal = 1.0;
        if (!drawing) heldTotal = std::max({ songEnd, drawnEnd, 1.0 }) * (drawMode ? 1.25 : 1.0) + (drawMode ? 8.0 : 0.0);
        const double total = heldTotal;

        // Whose notes these graphs are, at every moment.
        const Rectangle strip{ body.x, top, body.width, 16 };
        top += 18;
        DrawRectangleRec(strip, T.panel2);
        if (focus == -1) textFit("All channels together: analysis only", Rectangle{ strip.x + 6, strip.y, strip.width - 12, strip.height }, 11.5f, T.dim);
        else {
            const auto& bars = d.bars();
            int runLayer = -2; float runX = strip.x;
            const auto close = [&](float endX) {
                if (runLayer < 0 || runLayer >= (int)d.layers.size() || endX <= runX) return;
                const Color c = fromU32(d.layers[(size_t)runLayer].color);
                DrawRectangleRec(Rectangle{ runX, strip.y, endX - runX - 1, strip.height }, alpha(c, 0.5f));
                if (endX - runX > 30) textFit(d.layers[(size_t)runLayer].name, Rectangle{ runX + 4, strip.y, endX - runX - 8, strip.height }, 11.5f, T.text);
            };
            for (const Bar& br : bars) {
                const double sb = d.beatToSec(br.start);
                if (sb >= total) break;
                const int l = focus >= 0 ? focus : d.writeLayerAt(br.start);
                if (l != runLayer) { const float nx = strip.x + (float)(sb / total) * strip.width; close(nx); runLayer = l; runX = nx; }
            }
            close(strip.x + strip.width);
        }
        const float readout = 84;
        const Rectangle plots{ body.x, top, body.width, body.y + body.height - top - readout };
        const int rows = n == 1 ? 4 : 2 * n + 5;
        const float eH = drawMode ? std::max(150.f, plots.height * 0.42f) : 0.f;
        const float h = std::max(34.f, (plots.height - eH) / (float)(rows - (drawMode ? 1 : 0)));
        const float contentH2 = eH + h * (rows - (drawMode ? 1 : 0));
        const bool overE = false; (void)overE;
        if (!drawing) scrollArea(plots, panelScroll, contentH2, 40);
        float py = plots.y - panelScroll;
        const Rectangle eR{ plots.x, py, plots.width, (drawMode ? eH : h) - 2 };
        // The panels only change with the song, so they are drawn once and kept in a texture.
        static RenderTexture2D panels{};
        static size_t panelsKey = 0;
        if (panels.id == 0 || panels.texture.width != GetScreenWidth() || panels.texture.height != GetScreenHeight()) {
            if (panels.id != 0) UnloadRenderTexture(panels);
            panels = LoadRenderTexture(GetScreenWidth(), GetScreenHeight());
            panelsKey = 0;
        }
        size_t ck = (size_t)builtVersion * 1000003u + homesKey * 31u + (size_t)(total * 100.0) * 17u + (size_t)panelScroll * 13u + (size_t)plots.width * 7u + (size_t)plots.height * 5u + (size_t)plots.x * 3u + (drawMode ? 1u : 0u);
        for (const auto& kv : drawn) ck = ck * 131u + (size_t)kv.first + (size_t)std::lround(kv.second * 500.f);
        if (ck != panelsKey) {
            panelsKey = ck;
            BeginTextureMode(panels);
            ClearBackground(T.panel);
            // E first: felt mood as the exact curve, mood M behind it in steps, drawn M* on top.
        plotFrame(eR, "", T.accent, n > 1, eLo, eHi);
        stepCurve(eR, eLo, eHi, total, rgb(110, 113, 124), 1.f, [](const Frame& f) { return f.M; });
        feltCurve(eR, eLo, eHi, total, rgb(226, 170, 80), 1.8f, [](const Frame& f, double t) { return feltMood(f, t); });
        if (!drawn.empty()) {
            const double a = drawn.begin()->first / 10.0, z = drawn.rbegin()->first / 10.0;
            const float xa = eR.x + (float)(a / total) * eR.width, xz = eR.x + (float)(z / total) * eR.width;
            DrawRectangleRec(Rectangle{ xa, eR.y, std::max(1.f, xz - xa), eR.height }, rgb(92, 156, 246, 26));
            Vector2 prev{}; bool have = false;
            for (float px = xa; px <= xz; px += 1.f) {
                const Vector2 p{ px, yIn(eR, targetAt((px - eR.x) / eR.width * total), eLo, eHi) };
                if (have) DrawLineEx(prev, p, 1.f, rgb(230, 232, 236));
                prev = p; have = true;
            }
        }
        plotName(eR, n == 1 ? (drawMode ? "E: draw the felt tension you want (white). Felt tension in colour, T in grey" : "E  felt tension (T in grey)")
                                 : (drawMode ? "E: draw M* here (white). Felt mood Mf in colour, M in grey" : "E  felt mood Mf (M in grey)"), rgb(226, 170, 80));
        py += eR.height + 2;
        for (int k = 0; k < n && n > 1; ++k) {
            const Rectangle r{ plots.x, py, plots.width, h - 2 };
            plotFrame(r, "", homeColor(k), false, 0, 1);
            stepCurve(r, 0, 1, total, rgb(100, 103, 114), 1.f, [k](const Frame& f) { return f.P[(size_t)k]; });
            feltCurve(r, 0, 1, total, homeColor(k), 1.6f, [k](const Frame& f, double t) { return feltPull(f, (size_t)k, t); });
            plotName(r, "P  felt pull to " + d.homes[(size_t)k].scale.name() + " (raw P in grey)", homeColor(k));
            py += h;
        }
        for (int k = 0; k < n; ++k) {
            const Rectangle r{ plots.x, py, plots.width, h - 2 };
            plotFrame(r, "", homeColor(k), false, 0, 1.6);
            stepCurve(r, 0, 1.6, total, homeColor(k), 1.4f, [k](const Frame& f) { return f.T[(size_t)k]; });
            plotName(r, "T  tension to " + d.homes[(size_t)k].scale.name(), homeColor(k));
            py += h;
        }
        const struct { const char* name; Color c; double hi; std::function<double(const Frame&)> v; } rowsList[3] = {
            { "U  unrest = sum P T + \xCE\xBB H", rgb(224, 110, 90), 2.4, [](const Frame& f) { return f.U; } },
            { "H  not knowing which home", rgb(170, 130, 235), 1.0, [](const Frame& f) { return f.H; } },
            { "S  surprise = 1/2 sum |P - b|", T.good, 1.0, [](const Frame& f) { return f.S; } } };
        for (const auto& row : rowsList) {
            if (n == 1 && row.name[0] != 'S') continue;   // with one home U is T and H is 0
            const Rectangle r{ plots.x, py, plots.width, h - 2 };
            plotFrame(r, "", row.c, false, 0, row.hi);
            stepCurve(r, 0, row.hi, total, row.c, 1.4f, row.v);
            plotName(r, row.name, row.c);
            py += h;
        }
        {
            const Rectangle r{ plots.x, py, plots.width, h - 2 };
            plotFrame(r, "", T.dim, false, 0, 4);
            stepCurve(r, 0, 4, total, T.dim, 1.4f, [](const Frame& f) { return f.dt; });
            plotName(r, "dt  seconds per chord", T.dim);
        }
        // Bar numbers
        {
            const auto& bars = d.bars();
            float lastX = -1e9f;
            for (size_t bi = 0; bi < bars.size(); ++bi) {
                const double sb = d.beatToSec(bars[bi].start);
                if (sb > total) break;
                const float bx = plots.x + (float)(sb / total) * plots.width;
                if (bx - lastX < 34.f) continue;
                DrawLineEx(Vector2{ bx, plots.y + plots.height - 4 }, Vector2{ bx, plots.y + plots.height }, 1.f, T.faint);
                text(std::to_string(bi + 1), bx + 2, plots.y + plots.height - 15, 11, T.faint);
                lastX = bx;
            }
        }
            EndTextureMode();
        }
        BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);   // already blended once, on the way into the texture
        DrawTextureRec(panels.texture, Rectangle{ plots.x, (float)GetScreenHeight() - plots.y - plots.height, plots.width, -plots.height }, Vector2{ plots.x, plots.y }, WHITE);
        EndBlendMode();
        const float px = plots.x + (float)(playSec / total) * plots.width;
        DrawLineEx(Vector2{ px, plots.y }, Vector2{ px, plots.y + plots.height }, 1.f, T.bad);
        const Vector2 m = mouse();
        const bool hot = over(plots);
        double hoverSec = playSec;
        if (hot) { DrawLineEx(Vector2{ m.x, plots.y }, Vector2{ m.x, plots.y + plots.height }, 1.f, rgb(255, 255, 255, 60)); hoverSec = (m.x - plots.x) / plots.width * total; }
        // Drawing: every pixel you pass sets M* there; going back simply redraws.
        if (drawMode) {
            if (pressed(eR)) { drawing = true; lastDrawKey = -1; consumeClick(); }
            if (pressed(eR, MOUSE_BUTTON_RIGHT)) { drawn.clear(); consumeClick(); }
            if (drawing) {
                if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                    const int key = std::max(0, (int)std::lround(std::clamp((m.x - eR.x) / eR.width, 0.f, 1.f) * total * 10.0));
                    const float val = (float)(eHi - (eHi - eLo) * std::clamp((double)(m.y - eR.y) / eR.height, 0.0, 1.0));
                    if (lastDrawKey < 0) drawn[key] = val;
                    else {
                        const int a = std::min(key, lastDrawKey), z = std::max(key, lastDrawKey);
                        for (int q = a; q <= z; ++q) drawn[q] = z == a ? val : (q - lastDrawKey) * (val - lastDrawVal) / (float)(key - lastDrawKey) + lastDrawVal;
                    }
                    lastDrawKey = key; lastDrawVal = val;
                } else drawing = false;
            }
        }
        if (hot && pressed(plots) && !drawing && !(drawMode && CheckCollisionPointRec(m, eR))) { G.player.seek(hoverSec); timelineFocusBeat(d.secToBeat(hoverSec)); consumeClick(); }

        // The chord under the cursor, with its numbers in the formulas.
        const Frame* fp = frameAt(hoverSec);
        const Rectangle ro{ body.x, body.y + body.height - readout + 4, body.width, readout - 4 };
        DrawRectangleRec(ro, rgb(20, 21, 25));
        if (fp && fp->pcs && !fp->P.empty()) {
            const Frame& f = *fp;
            std::string romans;
            for (int k = 0; k < n; ++k) { if (k) romans += "  |  "; romans += tonal::romanOf(f.pcs, d.homes[(size_t)k].scale, f.bass); }
            std::string nameS;
            for (int p = 0; p < 12; ++p) if ((f.pcs >> p) & 1) { nameS += tonal::pcName(p); nameS += " "; }
            text(romans, ro.x + 8, ro.y + 3, 15, T.text, -1, true);
            if (focus != -1) { const int cl = focus >= 0 ? focus : d.writeLayerAt(f.beat); if (cl >= 0 && cl < (int)d.layers.size()) text(d.layers[(size_t)cl].name, ro.x + ro.width * 0.5f, ro.y + 5, 12, T.blue, 0); }
            text(nameS, ro.x + ro.width - 8, ro.y + 5, 12, T.dim, 1);
            char b[200];
            std::string pulls;
            if (n == 1) { std::snprintf(b, sizeof(b), "%s  T %.2f  felt tension %.2f", d.homes[0].scale.name().c_str(), f.T[0], feltPull(f, 0, std::min(hoverSec, f.sec + f.dt))); pulls = b; }
            else for (int k = 0; k < n; ++k) { std::snprintf(b, sizeof(b), "%s  P %.0f%%  b %.0f%%  T %.2f     ", d.homes[(size_t)k].scale.name().c_str(), f.P[(size_t)k] * 100, feltPull(f, (size_t)k, std::min(hoverSec, f.sec + f.dt)) * 100, f.T[(size_t)k]); pulls += b; }
            textFit(pulls, Rectangle{ ro.x + 8, ro.y + 23, ro.width - 16, 16 }, 12.5f, T.dim);
            std::snprintf(b, sizeof(b), "M %+.2f   Mf %+.2f   U %.2f   H %.2f   S %.2f   |dMf/dt| %.2f   bar %d", f.M, feltMood(f, std::min(hoverSec, f.sec + f.dt)), f.U, f.H, f.S, f.speed, d.barAt(f.beat) + 1);
            text(b, ro.x + 8, ro.y + 40, 12.5f, T.dim);
            std::snprintf(b, sizeof(b), "b \xE2\x86\x90 P + (b - P) e^(-dt/\xCF\x84)    dt = %.3f s    \xCF\x84 = %.3f s    old belief keeps %.1f%%", f.dt, tau, std::exp(-f.dt / tau) * 100.0);
            text(b, ro.x + 8, ro.y + 58, 12.5f, T.accent);
        } else text(frames.empty() ? "Draw a curve, then Write chords." : "Silence: the belief holds.", ro.x + 8, ro.y + 6, 13, T.faint);
    } else if (tab == 1) {
        // ── The tension clock: one scale, scale view, no time weighting ──────
        clockHome = std::clamp(clockHome, 0, (int)d.homes.size() - 1);
        for (int k = 0; k < (int)d.homes.size(); ++k)
            if (button(Rectangle{ body.x + k * 72.f, body.y, 68, 22 }, d.homes[(size_t)k].scale.name(), clockHome == k, T.accent, 12)) clockHome = k;
        const char* sizes[3] = { "3 notes", "+ 2 notes", "All played" };
        for (int i = 0; i < 3; ++i) if (button(Rectangle{ body.x + body.width - (3 - i) * 76.f, body.y, 72, 22 }, sizes[i], clockSize == 3 - i, T.accent, 12)) clockSize = 3 - i;
        buildClock(d.homes[(size_t)clockHome].scale);
        const Vector2 c{ body.x + body.width * 0.5f, body.y + 28 + (body.height - 80) * 0.5f };
        const float R = std::min(body.width * 0.46f, (body.height - 90) * 0.46f);
        const float maxT = 1.4f;
        const auto pos = [&](double angleDeg, double t) {
            const float a = (float)(angleDeg * DEG2RAD);
            return Vector2{ c.x + std::sin(a) * R * (float)(t / maxT), c.y - std::cos(a) * R * (float)(t / maxT) };
        };
        const struct { double v; const char* n; Color col; } ringList[3] = { { clockC.rings.a, "a", T.good }, { clockC.rings.b, "b", rgb(226, 170, 80) }, { clockC.rings.c, "c", T.blue } };
        for (const auto& rr : ringList) {
            const float rad = R * (float)(rr.v / maxT);
            if (rad > 1) DrawRing(c, rad - 0.6f, rad + 0.6f, 0, 360, 96, alpha(rr.col, 0.6f));
            char b[24]; std::snprintf(b, sizeof(b), "%s %.2f", rr.n, rr.v);
            text(b, c.x + 3, c.y - rad - 14, 11, rr.col);
        }
        // Outer outline: the 14 plain romans in angle order. Inner outline: what was played.
        std::vector<Vector2> outer;
        for (size_t i = 0; i < clockC.plain.size(); ++i) outer.push_back(pos(tonal::clockAngle(clockC.plain[i].degree, clockC.plain[i].minor), clockC.plainT[i]));
        for (size_t i = 0; i < outer.size(); ++i) DrawLineEx(outer[i], outer[(i + 1) % outer.size()], 1.f, rgb(96, 99, 110));
        for (size_t i = 0; i < clockC.plain.size(); ++i) {
            const bool was = clockC.playedSet.count(clockC.plain[i].pcs) != 0;
            DrawCircleV(outer[i], was ? 3.5f : 2.f, was ? T.text : rgb(96, 99, 110));
            text(clockC.plain[i].label, outer[i].x + 5, outer[i].y - 7, 12, was ? T.text : T.faint);
        }
        const auto& pl = clockC.played;
        for (size_t i = 0; i < pl.size(); ++i) {
            const Vector2 p = pos(pl[i].angle, pl[i].t), q = pos(pl[(i + 1) % pl.size()].angle, pl[(i + 1) % pl.size()].t);
            if (pl.size() > 1) DrawLineEx(p, q, 1.6f, alpha(rgb(226, 170, 80), 0.85f));
            DrawCircleV(p, 2.5f, rgb(226, 170, 80));
            if (over(Rectangle{ p.x - 5, p.y - 5, 10, 10 })) tooltip(pl[i].roman);
        }
        if (!pl.empty()) {
            char b[120];
            std::snprintf(b, sizeof(b), "%d played sets   min %.2f   median %.2f   mean %.2f   max %.2f", (int)pl.size(), clockC.lo, clockC.med, clockC.mean, clockC.hi);
            text(b, body.x + body.width * 0.5f, body.y + body.height - 38, 13, T.text, 0);
        }
        text("Radius is T in the scale view. Each distinct set counts once: no time weighting.", body.x + body.width * 0.5f, body.y + body.height - 19, 12, T.dim, 0);
    } else {
        // ── The two-home map ─────────────────────────────────────────────────
        if (d.homes.size() < 2) { text("The map needs two scales. Add a second one above.", body.x, body.y + 8, 15, T.dim); return; }
        buildMap();
        const double xMin = -1.0, xMax = kD + 1.0, yExt = 1.25;
        const float mapH = body.height - 24;
        const float sc = std::min(body.width / (float)(xMax - xMin), mapH / (float)(2 * yExt));
        const Vector2 origin{ body.x + body.width * 0.5f - (float)((xMin + xMax) * 0.5) * sc, body.y + mapH * 0.5f };
        const auto toS = [&](double x, double y2) { return Vector2{ origin.x + (float)x * sc, origin.y - (float)y2 * sc }; };
        const Color A = homeColor(0), B = homeColor(1);
        BeginScissorMode((int)body.x, (int)body.y, (int)body.width, (int)mapH);
        // Pull as flat bands, 50/50, 70/30, 90/10: P_A = 1 / (1 + exp(-(db - da)/s)).
        const int cell = 10;
        for (float py = body.y; py < body.y + mapH; py += cell)
            for (float px = body.x; px < body.x + body.width; px += cell) {
                const double wx = (px + cell * 0.5f - origin.x) / sc, wy = (origin.y - py - cell * 0.5f) / sc;
                const double da = std::sqrt(wx * wx + wy * wy), db = std::sqrt((wx - kD) * (wx - kD) + wy * wy);
                const double pa = 1.0 / (1.0 + std::exp(-(db - da) / d.params.s));
                const float band = (pa >= .9 || pa < .1) ? 0.30f : (pa >= .7 || pa < .3) ? 0.18f : 0.08f;
                DrawRectangle((int)px, (int)py, cell, cell, alpha(pa >= .5 ? A : B, band));
            }
        for (double t : { .25, .5, .75, 1.0 }) {
            DrawRing(toS(0, 0), (float)t * sc - .5f, (float)t * sc + .5f, 0, 360, 64, alpha(A, 0.3f));
            DrawRing(toS(kD, 0), (float)(t + kRb) * sc - .5f, (float)(t + kRb) * sc + .5f, 0, 360, 64, alpha(B, 0.3f));
        }
        DrawCircleV(toS(0, 0), 6, A); DrawCircleV(toS(kD, 0), 6, B);
        text(d.homes[0].scale.name(), toS(0, 0).x - 8, toS(0, 0).y + 8, 14, T.text, 1, true);
        text(d.homes[1].scale.name(), toS(kD, 0).x + 8, toS(kD, 0).y + 8, 14, T.text, -1, true);
        const Vector2 m = mouse();
        for (const auto& pt : mapC.pts) {
            const Vector2 p = toS(pt.x, pt.y);
            DrawCircleV(p, pt.size, alpha(WHITE, 0.82f));
            if (std::fabs(m.x - p.x) < 7 && std::fabs(m.y - p.y) < 7 && over(body)) tooltip(pt.tip);
        }
        const Frame* fp = frameAt(playSec);
        if (fp && fp->pcs && G.player.playing()) {
            const tonal::Emotion e = mapC.homes.describe(fp->pcs);
            const tonal::MapXY xy = tonal::mapXY(e.T[0], e.T[1], chordIsMajor(fp->pcs, d.homes[0].scale), kD, 0.0, kRb);
            DrawRing(toS(xy.x, xy.y), 8, 10, 0, 360, 24, T.bad);
        }
        EndScissorMode();
        text("Distance from each home is tension. Major chords lie below the axis. Bands split the pull at 50/50, 70/30, 90/10.", body.x + body.width * 0.5f, body.y + body.height - 19, 12, T.dim, 0);
    }
}
