#include <cstring>
// Paper.cpp -- the paper: the song written in scale degrees, in strict time, one block
// per bar and one row per instrument. It is a view of the same notes the timeline
// shows, so writing here changes the MIDI and editing there changes the paper.
//
// Each bar has its own grid, BPM, time and scale (click its heading). A column of
// degrees in one cell is a chord; cells in order are a line. You write degrees of the
// scale, not note names. A note off the grid sits in its nearest cell, marked with a
// small tick, and stays where it is until you write over it.
#include "App.h"
#include "Os.h"
#include <filesystem>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <map>

using namespace ui;
using namespace med;

bool paperFocus = false;

namespace {
std::string drumLetter(int key);
const Color kPaper = rgb(255, 255, 255), kInk = rgb(0, 0, 0), kPale = rgb(142, 142, 142), kRule = rgb(198, 198, 198);
struct PNote { double start, len; int pitch, vel, id, layer; };
struct BarInfo { std::vector<std::vector<PNote>> byLayer; };   // layer -> notes starting in this bar
struct Sys { int firstBar, lastBar; float y, h; std::vector<int> rows; std::vector<float> rowH; };

std::vector<BarInfo> barIndex;
std::vector<Sys> systems;
uint64_t builtVersion = 0;
float builtW = 0;
size_t builtKey = 0;
float scrollPaper = 0, cellW = 24.f;

struct Cursor { int bar = 0, layer = 0, cell = 0; } cur;
int octave = 0, pendingAcc = 0;
std::string romanBuf;

float pageUsable = 620.f;
// A bar with a very fine grid gets narrower cells, never a line wider than the page.
float barCellW(int grid) { return std::min(cellW, std::max(8.f, pageUsable / (float)grid)); }
int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
int basePitch(const Layer& l, const tonal::Scale& s) { return (l.baseOctave + 1) * 12 + s.root; }

void buildIndex() {
    Doc& d = G.doc;
    const int nb = (int)d.bars().size();
    barIndex.assign((size_t)nb, {});
    std::vector<const Note*> notes;
    d.collectPlayed(notes);
    for (const Note* n : notes) {
        const int b = d.barAt(n->start);
        if (b < 0 || b >= nb || n->layer >= d.layers.size()) continue;
        auto& by = barIndex[(size_t)b].byLayer;
        if (by.size() <= n->layer) by.resize(d.layers.size());
        by[n->layer].push_back({ n->start, n->len, n->pitch, n->vel, n->id, n->layer });
    }
    for (BarInfo& bi : barIndex) for (auto& v : bi.byLayer) std::sort(v.begin(), v.end(), [](const PNote& a, const PNote& b) { return a.start != b.start ? a.start < b.start : a.pitch < b.pitch; });
}
// Notes of a layer in a cell; a note belongs to its nearest cell.
void cellNotes(int bar, int layer, int cell, int grid, std::vector<const PNote*>& out) {
    out.clear();
    if (bar >= (int)barIndex.size()) return;
    const auto& by = barIndex[(size_t)bar].byLayer;
    if (layer >= (int)by.size()) return;
    const Bar& b = G.doc.bars()[(size_t)bar];
    const double step = b.beats / grid;
    for (const PNote& n : by[(size_t)layer]) {
        const int c = std::clamp((int)std::floor((n.start - b.start) / step + 0.5), 0, grid - 1);
        if (c != cell) continue;
        // The same pitch struck together by two instruments of a track is one written note.
        bool same = false;
        for (const PNote* o : out) if (o->pitch == n.pitch && n.start - o->start < 1.0 / 14.0) same = true;
        if (!same) out.push_back(&n);
    }
}
int maxStack(int bar, int layer, int grid) {
    int best = 1;
    std::vector<const PNote*> v;
    for (int c = 0; c < grid; ++c) { cellNotes(bar, layer, c, grid, v); best = std::max(best, (int)v.size()); }
    return best;
}
void buildLayout(float width) {
    Doc& d = G.doc;
    systems.clear();
    pageUsable = width - 124.f;
    int lastUsed = 0;
    for (int i = 0; i < (int)barIndex.size(); ++i) for (const auto& v : barIndex[(size_t)i].byLayer) if (!v.empty()) lastUsed = i;
    const int nb = std::min((int)d.bars().size(), std::max(lastUsed + 8, 16));
    float y = 8;
    int bar = 0;
    while (bar < nb) {
        Sys s; s.firstBar = bar; s.y = y;
        float x = 112;
        int last = bar;
        while (last < nb) {
            const float bw = d.gridOfBar(last) * barCellW(d.gridOfBar(last)) + 12;
            if (last > bar && x + bw > width - 10) break;
            x += bw; ++last;
        }
        s.lastBar = last - 1;
        // Rows: instruments you work on with something here, and the one you write to.
        for (int li = 0; li < (int)d.layers.size(); ++li) {
            const Layer& l = d.layers[(size_t)li];
            if (l.hidden) continue;
            bool any = false;
            for (int b = s.firstBar; b <= s.lastBar && !any; ++b) {
                if (b < d.layers[(size_t)li].paperFrom - 1) continue;
                if (b < (int)barIndex.size() && li < (int)barIndex[(size_t)b].byLayer.size() && !barIndex[(size_t)b].byLayer[(size_t)li].empty()) any = true;
            }
            for (int b = s.firstBar; b <= s.lastBar && !any; ++b) if (d.writeLayerAt(d.bars()[(size_t)b].start) == li) any = true;
            if ((any && l.editing) || li == G.activeLayer) s.rows.push_back(li);
        }
        if (s.rows.empty() && !d.layers.empty()) s.rows.push_back(std::clamp(G.activeLayer, 0, (int)d.layers.size() - 1));
        float h = 44;
        for (int li : s.rows) {
            int stack = 1;
            for (int b = s.firstBar; b <= s.lastBar; ++b) stack = std::max(stack, maxStack(b, li, d.gridOfBar(b)));
            const float rh = std::max(38.f, stack * 15.f + 18.f);
            s.rowH.push_back(rh);
            h += rh;
        }
        s.h = h + 14;
        y += s.h;
        systems.push_back(std::move(s));
        bar = last;
    }
}

// ── Writing ──────────────────────────────────────────────────────────────────
// Writing in a row makes it this bar's channel, until a later bar says otherwise.
void setBarChannel(int bar, int layer) {
    Doc& d = G.doc;
    if (d.writeLayerAt(d.bars()[(size_t)bar].start) == layer) return;
    snapshot();
    d.barProps[bar].writeLayer = layer;
    changed();
}
void moveCursor(int dCell) {
    Doc& d = G.doc;
    int grid = d.gridOfBar(cur.bar);
    cur.cell += dCell;
    while (cur.cell >= grid) { cur.cell -= grid; ++cur.bar; grid = d.gridOfBar(cur.bar); }
    while (cur.cell < 0 && cur.bar > 0) { --cur.bar; grid = d.gridOfBar(cur.bar); cur.cell += grid; }
    cur.cell = std::max(0, cur.cell);
}
double cellStart(int bar, int cell) { const Bar& b = G.doc.bars()[(size_t)bar]; return b.start + b.beats * cell / G.doc.gridOfBar(bar); }
double cellLen(int bar) { const Bar& b = G.doc.bars()[(size_t)bar]; return b.beats / G.doc.gridOfBar(bar); }
void removeNotesById(const std::vector<int>& ids) {
    G.doc.forEachLane([&](Lane& l) {
        l.notes.erase(std::remove_if(l.notes.begin(), l.notes.end(), [&](const Note& n) { return std::find(ids.begin(), ids.end(), n.id) != ids.end(); }), l.notes.end());
    });
}
void writeDegree(int degree) {
    Doc& d = G.doc;
    const Layer& l = d.layers[(size_t)cur.layer];
    const double at = cellStart(cur.bar, cur.cell);
    const tonal::Scale sc = currentScaleAt(at);
    const int pitch = std::clamp(basePitch(l, sc) + tonal::scaleSteps(sc.type)[(size_t)degree] + pendingAcc + 12 * octave, 0, 127);
    pendingAcc = 0;
    std::vector<const PNote*> v;
    cellNotes(cur.bar, cur.layer, cur.cell, d.gridOfBar(cur.bar), v);
    snapshot();
    for (const PNote* n : v) if (n->pitch == pitch) { removeNotesById({ n->id }); changed(); return; }   // written twice: gone
    d.addNote(*d.playedLaneAt(at), pitch, cur.layer, at, cellLen(cur.bar));
    changed();
    previewNote(cur.layer, pitch, true);
    previewNote(cur.layer, pitch, false);
}
void clearCell() {
    std::vector<const PNote*> v;
    cellNotes(cur.bar, cur.layer, cur.cell, G.doc.gridOfBar(cur.bar), v);
    if (v.empty()) return;
    std::vector<int> ids; for (const PNote* n : v) ids.push_back(n->id);
    snapshot(); removeNotesById(ids); changed();
}
void changeLength(int cells) {
    std::vector<const PNote*> v;
    cellNotes(cur.bar, cur.layer, cur.cell, G.doc.gridOfBar(cur.bar), v);
    if (v.empty()) return;
    std::vector<int> ids; for (const PNote* n : v) ids.push_back(n->id);
    const double step = cellLen(cur.bar);
    snapshot();
    G.doc.forEachLane([&](Lane& l) { for (Note& n : l.notes) if (std::find(ids.begin(), ids.end(), n.id) != ids.end()) n.len = std::max(step, n.len + cells * step); l.sortNotes(); });
    G.doc.noteContentEnd();
    changed();
}
// A plain roman of the scale: "VI", "iv"... written as a column of three degrees.
bool writeRoman(const std::string& r) {
    static const char* names[7] = { "i", "ii", "iii", "iv", "v", "vi", "vii" };
    std::string low = r;
    for (char& c : low) c = (char)std::tolower((unsigned char)c);
    int deg = -1;
    for (int i = 0; i < 7; ++i) if (low == names[i]) deg = i;
    if (deg < 0) return false;
    const bool minor = std::islower((unsigned char)r[0]) != 0;
    Doc& d = G.doc;
    const Layer& l = d.layers[(size_t)cur.layer];
    const double at = cellStart(cur.bar, cur.cell);
    const tonal::Scale sc = currentScaleAt(at);
    const int root = basePitch(l, sc) + tonal::scaleSteps(sc.type)[(size_t)deg] + 12 * octave;
    snapshot();
    Lane& lane = *d.playedLaneAt(at);
    for (int off : { 0, minor ? 3 : 4, 7 }) d.addNote(lane, root + off, cur.layer, at, cellLen(cur.bar));
    changed();
    return true;
}
void keyboard() {
    Doc& d = G.doc;
    if (d.layers.empty()) return;
    cur.layer = std::clamp(cur.layer, 0, (int)d.layers.size() - 1);
    const bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    if (!romanBuf.empty()) {
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) {
            if (writeRoman(romanBuf)) moveCursor(1); else say(romanBuf + " is not a plain roman: i ii iii iv v vi vii");
            romanBuf.clear();
        } else if (IsKeyPressed(KEY_ESCAPE)) romanBuf.clear();
        else if (IsKeyPressed(KEY_BACKSPACE)) romanBuf.pop_back();
    } else {
        if (IsKeyPressed(KEY_ESCAPE)) { paperFocus = false; return; }
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_TAB) || IsKeyPressedRepeat(KEY_RIGHT)) moveCursor(1);
        if (IsKeyPressed(KEY_LEFT) || IsKeyPressedRepeat(KEY_LEFT)) moveCursor(-1);
        const auto rowStep = [&](int dir) {
            std::vector<int> rows;
            for (const Sys& s : systems) if (cur.bar >= s.firstBar && cur.bar <= s.lastBar) rows = s.rows;
            auto it = std::find(rows.begin(), rows.end(), cur.layer);
            if (it == rows.end() || rows.empty()) return;
            const int idx = std::clamp((int)(it - rows.begin()) + dir, 0, (int)rows.size() - 1);
            cur.layer = rows[(size_t)idx]; G.activeLayer = cur.layer; setBarChannel(cur.bar, cur.layer);
        };
        if (IsKeyPressed(KEY_UP)) { if (ctrl) octave = std::min(4, octave + 1); else rowStep(-1); }
        if (IsKeyPressed(KEY_DOWN)) { if (ctrl) octave = std::max(-4, octave - 1); else rowStep(1); }
        if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_DELETE)) clearCell();
    }
    for (int c = GetCharPressed(); c > 0; c = GetCharPressed()) {
        if (!romanBuf.empty() || c == 'i' || c == 'I' || c == 'v' || c == 'V') {
            if (c == 'i' || c == 'I' || c == 'v' || c == 'V') romanBuf.push_back((char)c);
            continue;
        }
        if (c >= '1' && c <= '7') writeDegree(c - '1');
        else if (c == '#') pendingAcc = 1;
        else if (c == 'b') pendingAcc = -1;
        else if (c == '+' || c == '=') octave = std::min(4, octave + 1);
        else if (c == '-') octave = std::max(-4, octave - 1);
        else if (c == ' ') moveCursor(1);
        else if (c == ']') changeLength(1);
        else if (c == '[') changeLength(-1);
    }
}
} // namespace

void drawPaper(Rectangle area) {
    Doc& d = G.doc;
    DrawRectangleRec(area, T.panel);
    DrawLineEx(Vector2{ area.x, area.y }, Vector2{ area.x, area.y + area.height }, 1.f, T.line);

    // Header
    text("Paper", area.x + 12, area.y + 7, 15, T.text, -1, true);
    text("scale degrees in strict time", area.x + 58, area.y + 9, 13, T.dim);
    {
        const Rectangle minus{ area.x + area.width - 62, area.y + 5, 24, 22 }, plusR{ area.x + area.width - 34, area.y + 5, 24, 22 };
        if (button(minus, "-")) { cellW = std::max(16.f, cellW - 3.f); builtW = 0; }
        if (button(plusR, "+")) { cellW = std::min(70.f, cellW + 3.f); builtW = 0; }
    }
    {
        float bx = area.x + area.width - 170 - 8;
        const auto sw = [&](const char* label, bool& v, const char* tip) {
            const float w = textWidth(label, 11.5f) + 16; bx -= w;
            const Rectangle r{ bx, area.y + 5, w, 22 };
            if (button(r, label, v, T.accent, 11.5f)) { v = !v; changed(); }
            hoverTip(r, tip); bx -= 4;
        };
        sw("Accents", d.paper.accents, "PDF: mark the note each line leaps to");
        sw("Break at changes", d.paper.breakAtChange, "PDF: a new line where the scale or tempo changes");
        sw("BPM each bar", d.paper.bpmEveryBar, "PDF: the tempo over every bar");
    }
    if (button(Rectangle{ area.x + area.width - 170, area.y + 5, 100, 22 }, "Export PDF", false, T.accent, 12)) exportPaperPdf();
    hoverTip(Rectangle{ area.x + area.width - 170, area.y + 5, 100, 22 }, "Writes this paper as an A4 PDF, with the variants you are listening to.");
    const Rectangle page{ area.x + 8, area.y + 56, area.width - 16, area.height - 62 };
    // Help strip
    {
        const std::string oct = octave == 0 ? "base octave" : (octave > 0 ? "octave +" : "octave ") + std::to_string(octave);
        std::string help = paperFocus ? "1-7 write   # b sharp, flat   + - octave (" + oct + ")   space next   [ ] shorter, longer   i v .. Enter: a roman   Del clear   Esc stop writing"
                                      : "Click a cell to type, right-click to pick a degree. That row becomes the bar's channel (shaded).   Click a heading for grid, BPM, time, scale.";
        if (!romanBuf.empty()) help = "Roman: " + romanBuf + "   then Enter writes the chord, Esc cancels";
        if (!G.lastPdf.empty() && !paperFocus) {
            textFit("PDF stored at " + G.lastPdf, Rectangle{ area.x + 12, area.y + 30, area.width - 170, 20 }, 13, T.dim);
            hoverTip(Rectangle{ area.x + 12, area.y + 30, area.width - 170, 20 }, G.lastPdf);
            if (button(Rectangle{ area.x + area.width - 152, area.y + 30, 96, 20 }, "Show in folder", false, T.accent, 11.5f)) os::revealFile(G.lastPdf);
            if (button(Rectangle{ area.x + area.width - 52, area.y + 30, 44, 20 }, "Open", false, T.accent, 11.5f)) os::openDocument(G.lastPdf);
        } else
        textFit(help, Rectangle{ area.x + 12, area.y + 30, area.width - 24, 20 }, 13, paperFocus ? T.accent : T.dim);
    }

    size_t key = (size_t)G.activeLayer;
    for (const Layer& l : d.layers) key = key * 3 + (l.hidden ? 2 : l.editing ? 1 : 0);
    if (builtVersion != G.version || builtKey != key) { buildIndex(); builtW = 0; builtVersion = G.version; builtKey = key; }
    if (builtW != page.width) { buildLayout(page.width); builtW = page.width; }

    DrawRectangleRec(page, kPaper);
    if (d.layers.empty()) { text("No instruments yet: add a channel on the left.", page.x + 20, page.y + 20, 15, kInk); return; }
    if (d.homes.empty()) {
        const Rectangle r{ page.x + page.width - 200, page.y + 6, 190, 24 };
        if (button(r, "Choose scales", false, T.accent, 13)) G.modal = App::Modal::Scales;
    }
    float contentH = 0;
    if (!systems.empty()) contentH = systems.back().y + systems.back().h + 12;

    // The timeline scrolled: come to the same place. Both ways keep the position inside a line.
    if (G.linkScroll && G.linkFrom == 1 && !systems.empty()) {
        for (const Sys& s : systems) {
            const double b0 = d.bars()[(size_t)s.firstBar].start, b1 = (size_t)s.lastBar + 1 < d.bars().size() ? d.bars()[(size_t)s.lastBar + 1].start : b0 + 4.0;
            if (G.linkBeat < b1 || &s == &systems.back()) { scrollPaper = s.y + s.h * (float)std::clamp((G.linkBeat - b0) / std::max(1e-6, b1 - b0), 0.0, 1.0); break; }
        }
        G.linkFrom = 0;
    }
    const float paperBefore = scrollPaper;
    scrollArea(page, scrollPaper, contentH, 60);
    if (G.linkScroll && std::fabs(scrollPaper - paperBefore) > 0.5f && !systems.empty()) {
        for (const Sys& s : systems) {
            if (scrollPaper >= s.y + s.h && &s != &systems.back()) continue;
            const double b0 = d.bars()[(size_t)s.firstBar].start, b1 = (size_t)s.lastBar + 1 < d.bars().size() ? d.bars()[(size_t)s.lastBar + 1].start : b0 + 4.0;
            G.linkBeat = b0 + (b1 - b0) * std::clamp((double)(scrollPaper - s.y) / std::max(1.f, s.h), 0.0, 1.0);
            G.linkFrom = 2;
            break;
        }
    }

    if (paperFocus && G.modal == App::Modal::None && !menuOpen()) keyboard();
    else while (paperFocus && GetCharPressed() > 0) {}

    const double playBeat = d.secToBeat(G.player.positionSec());
    const int playBar = d.barAt(playBeat);
    if (G.follow && G.player.playing() && !G.linkScroll)
        for (const Sys& s : systems) if (playBar >= s.firstBar && playBar <= s.lastBar) {
            if (s.y < scrollPaper || s.y + s.h > scrollPaper + page.height) scrollPaper = std::max(0.f, s.y - 10);
        }

    BeginScissorMode((int)page.x, (int)page.y, (int)page.width, (int)page.height);
    std::vector<const PNote*> v;
    tonal::Scale prevScale{ -1, 0 };
    double prevBpm = -1; int prevNum = 0, prevDen = 0;
    for (const Sys& s : systems) {
        const float sy = page.y + s.y - scrollPaper;
        // Remember what the bars before declared, even when they are scrolled away.
        if (sy > page.y + page.height) break;
        const bool visible = sy + s.h >= page.y;
        float x = page.x + 112;
        if (visible) {
            // Another channel on this line: it gets a row and takes over from this bar.
            const Rectangle addR{ page.x + 15, sy + 22, 70, 16 };
            text("+ channel", addR.x, addR.y, 12, over(addR) ? kInk : kPale);
            if (pressed(addR)) {
                std::vector<Item> items;
                const int firstBar = s.firstBar;
                for (int li = 0; li < (int)d.layers.size(); ++li)
                    if (!d.layers[(size_t)li].hidden && !d.layers[(size_t)li].drum) items.push_back(Item(d.layers[(size_t)li].name, [li, firstBar] { G.doc.layers[(size_t)li].editing = true; setBarChannel(firstBar, li); builtW = 0; }));
                openMenu(std::move(items), addR.x, addR.y + 16);
                consumeClick();
            }
            float ry = sy + 44;
            for (size_t r = 0; r < s.rows.size(); ++r) {
                const Layer& l = d.layers[(size_t)s.rows[r]];
                const Color col = kInk;
                DrawRectangleRounded(Rectangle{ page.x + 6, ry + 3, 5, s.rowH[r] - 8 }, 0.5f, 3, col);
                const bool isActive = s.rows[r] == G.activeLayer;
                textFit(l.name, Rectangle{ page.x + 15, ry + 2, 94, 18 }, 13, kInk, -1, isActive);
                char oct[16]; std::snprintf(oct, sizeof(oct), "oct %d", l.baseOctave);
                text(oct, page.x + 15, ry + 20, 11, kPale);
                // The octave a row is written around.
                const Rectangle dn{ page.x + 58, ry + 20, 16, 13 }, up{ page.x + 76, ry + 20, 16, 13 };
                if (over(dn)) DrawRectangleRec(dn, kRule);
                if (over(up)) DrawRectangleRec(up, kRule);
                text("-", dn.x + 8, dn.y - 2, 13, kInk, 0); text("+", up.x + 8, up.y - 2, 13, kInk, 0);
                if (pressed(dn)) { d.layers[(size_t)s.rows[r]].baseOctave = std::max(0, l.baseOctave - 1); G.dirty = true; consumeClick(); }
                if (pressed(up)) { d.layers[(size_t)s.rows[r]].baseOctave = std::min(8, l.baseOctave + 1); G.dirty = true; consumeClick(); }
                ry += s.rowH[r];
            }
        }
        for (int bar = s.firstBar; bar <= s.lastBar; ++bar) {
            const Bar& b = d.bars()[(size_t)bar];
            const int grid = d.gridOfBar(bar);
            const float cellW = barCellW(grid);   // this bar's own width of a cell
            const float bw = grid * cellW + 12;
            const auto scales = d.scalesOfBar(bar);
            const tonal::Scale sc = scales.empty() ? tonal::Scale{ 0, tonal::Maj } : scales[0];
            const double paperBpm = d.paperBpmAt(bar);
            const double bpm = paperBpm > 0.0 ? paperBpm : d.bpmAt(b.start);
            if (visible) {
                // Bar heading: click for its settings. Scale, BPM and time only where they change.
                const Rectangle head{ x, sy + 2, bw - 4, 40 };
                if (over(head)) DrawRectangleRec(head, rgb(226, 226, 226));
                text(std::to_string(bar + 1), x + 4, sy + 3, 12, kPale);
                float tx = x + 26;
                if (sc != prevScale) {
                    std::string name = sc.name();
                    if (scales.size() > 1) name += " | " + scales[1].name();
                    text(name, tx, sy + 2, 14, kInk, -1, true);
                }
                std::string small;
                char tmp[48];
                if (bpm != prevBpm) { std::snprintf(tmp, sizeof(tmp), paperBpm > 0.0 ? "%.0f BPM (paper)  " : "%.0f BPM  ", bpm); small += tmp; }
                if (b.num != prevNum || b.den != prevDen) { std::snprintf(tmp, sizeof(tmp), "%d/%d  ", b.num, b.den); small += tmp; }
                if (!small.empty()) text(small, x + 4, sy + 19, 12, kPale);
                // Notes this grid can't hold: they keep their real time and show the distance.
                int offNotes = 0;
                if (bar < (int)barIndex.size())
                    for (const auto& lay : barIndex[(size_t)bar].byLayer) for (const PNote& pn : lay) {
                        const double st = b.beats / grid, of = (pn.start - b.start) / st;
                        if (std::fabs(of - std::round(of)) * st > 0.03) ++offNotes;
                    }
                if (offNotes > 0) text(std::to_string(offNotes) + " off grid", x + bw - 8, sy + 3, 11, rgb(114, 114, 114), 1);
                if (pressed(head)) { G.modal = App::Modal::BarSettings; G.modalBar = bar; consumeClick(); }
                hoverTip(head, "Bar " + std::to_string(bar + 1) + ": grid, BPM, time and scale");
                // A part with variants says which one you read.
                Branch* br = nullptr;
                std::function<void(Lane&)> find = [&](Lane& l) {
                    for (Branch& bb : l.branches) if (b.start + 1e-6 >= bb.start && b.start < bb.end) { br = &bb; if (!bb.lanes.empty()) find(bb.lanes[(size_t)std::clamp(bb.playedLane(), 0, (int)bb.lanes.size() - 1)]); }
                };
                find(d.root);
                if (br && !br->lanes.empty() && bar == d.barAt(br->start)) {
                    const Lane& pl = br->lanes[(size_t)std::clamp(br->playedLane(), 0, (int)br->lanes.size() - 1)];
                    const Rectangle chip{ x + 4, sy + 30, std::min(bw - 12, 110.f), 13 };
                    DrawRectangleRounded(chip, 0.4f, 3, rgb(192, 192, 192));
                    textFit("variant: " + pl.name + "  >", Rectangle{ chip.x + 3, chip.y, chip.width - 6, chip.height }, 10.5f, kInk);
                    if (pressed(chip)) { br->listenLane = (br->playedLane() + 1) % (int)br->lanes.size(); ++G.version; consumeClick(); }
                    hoverTip(chip, "Click: read and write the next variant here");
                }
            }
            prevScale = sc; prevBpm = bpm; prevNum = b.num; prevDen = b.den;
            if (!visible) { x += bw; continue; }

            // The rows
            float ry = sy + 44;
            for (size_t r = 0; r < s.rows.size(); ++r) {
                const int li = s.rows[r];
                const Layer& l = d.layers[(size_t)li];
                const float rh = s.rowH[r];
                const Color col = kInk;
                // The channel this bar writes on, and the graphs read.
                if (d.writeLayerAt(b.start) == li) {
                    DrawRectangleRec(Rectangle{ x, ry, grid * cellW + 2, rh - 1 }, rgb(0, 0, 0, 14));
                    DrawRectangleRec(Rectangle{ x, ry, 2.f, rh - 1 }, col);
                }
                DrawLineEx(Vector2{ x, ry + rh - 1 }, Vector2{ x + grid * cellW + 2, ry + rh - 1 }, 1.f, kRule);
                for (int c = 0; c < grid; ++c) {
                    const Rectangle cell{ x + 2 + c * cellW, ry, cellW, rh - 1 };
                    const bool isCur = paperFocus && cur.bar == bar && cur.layer == li && cur.cell == c;
                    if (isCur) { DrawRectangleRec(cell, rgb(216, 216, 216)); DrawRectangleLinesEx(cell, 1.4f, rgb(140, 140, 140)); }
                    else if (over(cell)) DrawRectangleRec(cell, rgb(232, 232, 232));
                    if (playBar == bar && playBeat >= cellStart(bar, c) && playBeat < cellStart(bar, c) + cellLen(bar)) DrawRectangleRec(cell, rgb(121, 121, 121, 40));
                    if (c > 0) DrawLineEx(Vector2{ cell.x, ry + 8 }, Vector2{ cell.x, ry + rh - 8 }, 1.f, rgb(220, 220, 220));
                    if (pressed(cell)) {
                        cur.bar = bar; cur.layer = li; cur.cell = c;
                        G.activeLayer = li; paperFocus = true;
                        setBarChannel(bar, li);
                        G.targetLane = d.playedLaneAt(cellStart(bar, c))->id;
                        consumeClick();
                    }
                    // Right-click: choose a degree with the mouse.
                    if (pressed(cell, MOUSE_BUTTON_RIGHT)) {
                        cur.bar = bar; cur.layer = li; cur.cell = c; G.activeLayer = li; paperFocus = true;
                        setBarChannel(bar, li);
                        std::vector<Item> items;
                        for (int dg = 0; dg < 7; ++dg) items.push_back(Item(std::to_string(dg + 1) + "   " + tonal::pcName(sc.degree(dg)), [dg] { writeDegree(dg); }));
                        items.push_back(Item::sep());
                        items.push_back(Item("Octave up", [] { octave = std::min(4, octave + 1); }));
                        items.push_back(Item("Octave down", [] { octave = std::max(-4, octave - 1); }));
                        items.push_back(Item("Clear this cell", [] { clearCell(); }));
                        openMenu(std::move(items), mouse().x, mouse().y);
                        consumeClick();
                    }
                    cellNotes(bar, li, c, grid, v);
                    if (v.empty()) continue;
                    // Onsets closer than 1/14 beat are one chord; several onsets in a cell run side by side.
                    std::vector<std::vector<const PNote*>> groups;
                    for (const PNote* n : v) {
                        if (!groups.empty() && n->start - groups.back().back()->start < 1.0 / 14.0) groups.back().push_back(n);
                        else groups.push_back({ n });
                    }
                    const float sw = cellW / (float)groups.size();
                    for (size_t gi = 0; gi < groups.size(); ++gi) {
                        auto& g = groups[gi];
                        std::sort(g.begin(), g.end(), [](const PNote* a, const PNote* b2) { return a->pitch > b2->pitch; });
                        const float cx = cell.x + sw * (gi + 0.5f);
                        const float stackH = (float)g.size() * 15.f;
                        float ty = ry + std::max(2.f, (rh - stackH) * 0.5f - 1);
                        const float size = groups.size() > 1 ? 11.f : 14.f;
                        tonal::Mask m = 0;
                        for (const PNote* n : g) {
                            m |= (tonal::Mask)(1u << (n->pitch % 12));
                            const int oct = floorDiv(n->pitch - basePitch(l, sc), 12);
                            std::string t = l.drum ? drumLetter(n->pitch) : tonal::degreeLabel(n->pitch % 12, sc);
                            if (scales.size() > 1 && !l.drum) t += "|" + tonal::degreeLabel(n->pitch % 12, scales[1]);
                            if (!l.drum) { for (int o = 0; o < std::abs(oct) && o < 3; ++o) t += oct > 0 ? "\xE2\x86\x91" : "\xE2\x86\x93"; }
                            // The real distance inside the cell: off-grid notes sit where they sound.
                            const float shiftX = groups.size() == 1 ? std::clamp((float)((n->start - cellStart(bar, c)) / cellLen(bar)) * cellW, -cellW * 0.5f, cellW * 0.5f) : 0.f;
                            text(t, cx + shiftX, ty, size, kInk, 0, n->vel > 105);
                            // Off the grid: a small tick. It stays where it is until you write over it.
                            const double offGrid = n->start - cellStart(bar, c);
                            if (std::fabs(offGrid) > 0.03 && groups.size() == 1) {
                                char ob[16]; std::snprintf(ob, sizeof(ob), "%+.2f", offGrid);
                                text(ob, cx, ty + 12, 9.5f, rgb(114, 114, 114), 0);
                            }
                            if (n->len < cellLen(bar) * 0.5) text("\xC2\xB7", cx + 7, ty - 1, size, kPale, -1);
                            ty += 15.f;
                        }
                        // Chords get their roman under them.
                        if (g.size() >= 3 && cellW >= 20.f && !l.drum && groups.size() == 1) {
                            const std::string rom = tonal::romanOf(m, sc);
                            textFit(rom, Rectangle{ cell.x - 8, ry + rh - 13, cellW + 16, 12 }, 10.f, rgb(88, 88, 88), 0);
                        }
                    }
                    // Let ring: a line to where it ends.
                    const PNote* longest = v.front();
                    for (const PNote* n : v) if (n->len > longest->len) longest = n;
                    if (longest->len > cellLen(bar) * 1.4) {
                        const float cells = (float)(longest->len / cellLen(bar));
                        const float endX = std::min(cell.x + cells * cellW, x + 2 + grid * cellW);
                        DrawLineEx(Vector2{ cell.x + cellW * 0.5f + 8, ry + rh - 5 }, Vector2{ endX - 2, ry + rh - 5 }, 1.6f, alpha(col, 0.8f));
                    }
                }
                ry += rh;
            }
            DrawLineEx(Vector2{ x + grid * cellW + 4, sy + 26 }, Vector2{ x + grid * cellW + 4, ry - 2 }, 1.4f, rgb(112, 112, 112));
            x += bw;
        }
    }
    EndScissorMode();
    G.paperCursorBeat = paperFocus && cur.bar < (int)d.bars().size() ? cellStart(cur.bar, cur.cell) : -1.0;
    if (paperFocus && pressed(Rectangle{ 0, 0, area.x, (float)GetScreenHeight() })) paperFocus = false;
}

// ── The paper as a PDF: A4, the same marks, every channel with notes ─────────
namespace {
struct PdfOut {
    std::vector<std::string> pages;
    std::string cur;
    static std::string esc(const std::string& s) {
        std::string out;
        for (size_t i = 0; i < s.size(); ++i) {
            unsigned char c = (unsigned char)s[i];
            if (c >= 0xC0 && c < 0xE0 && i + 1 < s.size()) { const int u = ((c & 0x1F) << 6) | ((unsigned char)s[++i] & 0x3F); c = u < 256 ? (unsigned char)u : '?'; }
            else if (c >= 0xE0) { i += c >= 0xF0 ? 3 : 2; c = '?'; }
            if (c == '(' || c == ')' || c == '\\') out.push_back('\\');
            out.push_back((char)c);
        }
        return out;
    }
    void text(float x, float y, float size, const std::string& s, int font = 1, Color c = BLACK) {
        char b[96]; std::snprintf(b, sizeof(b), "BT /F%d %.1f Tf %.3f %.3f %.3f rg %.2f %.2f Td (", font, size, c.r / 255.f, c.g / 255.f, c.b / 255.f, x, 842.f - y);
        cur += b; cur += esc(s); cur += ") Tj ET\n";
    }
    void line(float x0, float y0, float x1, float y1, float w, Color c) {
        char b[128]; std::snprintf(b, sizeof(b), "%.2f w %.3f %.3f %.3f RG %.2f %.2f m %.2f %.2f l S\n", w, c.r / 255.f, c.g / 255.f, c.b / 255.f, x0, 842.f - y0, x1, 842.f - y1);
        cur += b;
    }
    void flush() { if (!cur.empty()) { pages.push_back(cur); cur.clear(); } }
    static float width(const std::string& s, float size) { return (float)s.size() * size * 0.52f; }
};
// A drum hit by its General MIDI sound: K kick, S snare, H hi-hat...
std::string drumLetter(int key) {
    switch (key) {
        case 35: case 36: return "K";
        case 37: return "Rs";
        case 38: case 40: return "S";
        case 39: return "Cl";
        case 42: return "H";
        case 44: return "Hp";
        case 46: return "Ho";
        case 41: case 43: return "Tl";
        case 45: case 47: return "Tm";
        case 48: case 50: return "Th";
        case 49: case 52: case 55: case 57: return "Cr";
        case 51: case 53: case 59: return "Rd";
        case 54: return "Tb";
        case 56: return "Cb";
        default: return "x";
    }
}
std::string* g_paperDump = nullptr;   // tests: every printed group, as text

// A chord as a roman of the bar's scale: the case says major or minor, then
// o diminished, + augmented, 5 a power chord, 7 / maj7 a seventh. Off the scale: b or # first.
std::string chordRoman(tonal::Mask m, int bassPc, const tonal::Scale& s) {
    static const char* R[7] = { "I", "II", "III", "IV", "V", "VI", "VII" };
    const auto has = [&](int root, int iv) { return ((m >> ((root + iv) % 12)) & 1) != 0; };
    const int n = tonal::countBits(m);
    std::vector<int> roots;
    if (bassPc >= 0) roots.push_back(bassPc);
    for (int pc = 0; pc < 12; ++pc) if (((m >> pc) & 1) && pc != bassPc) roots.push_back(pc);
    for (const int root : roots) {
        std::string q; bool lower = false;
        if (n == 2 && has(root, 7)) q = "5";                        // power chord
        else if (n == 2 && has(root, 6)) { q = "b5"; }               // a fifth flattened
        else if (n == 2 && has(root, 4)) q = " no5";                 // a third alone: the triad it belongs to
        else if (n == 2 && has(root, 3)) { q = " no5"; lower = true; }
        else if (n >= 3 && n <= 4) {
            const bool M3 = has(root, 4), m3 = has(root, 3), P5 = has(root, 7), d5 = has(root, 6), A5 = has(root, 8);
            int used = 1;
            if (M3 && P5) { used += 2; }
            else if (m3 && P5) { used += 2; lower = true; }
            else if (m3 && d5) { used += 2; lower = true; q = "o"; }
            else if (M3 && A5) { used += 2; q = "+"; }
            else continue;
            if (n == 4) {
                if (has(root, 10)) q += "7";
                else if (has(root, 11)) q += "maj7";
                else {                                                   // a triad and one more note: add2, add4, add6
                    static const char* ADD[12] = { "", "addb2", "add2", "", "", "add4", "add#4", "", "addb6", "add6", "", "" };
                    int extra = -1;
                    for (int iv = 1; iv < 12; ++iv) if (has(root, iv) && iv != 7 && iv != 4 && iv != 3 && iv != 6 && iv != 8) extra = iv;
                    if (extra < 0 || !*ADD[extra]) continue;
                    q += std::string(" ") + ADD[extra];
                }
                ++used;
            }
            if (used != n) continue;
        } else continue;
        std::string acc; int deg = -1;
        for (int i = 0; i < 7; ++i) if (s.degree(i) == root) deg = i;
        if (deg < 0) for (int i = 0; i < 7; ++i) if ((s.degree(i) + 1) % 12 == root) { deg = i; acc = "#"; }
        if (deg < 0) for (int i = 0; i < 7; ++i) if ((s.degree(i) + 11) % 12 == root) { deg = i; acc = "b"; }
        if (deg < 0) continue;
        std::string r = R[deg];
        if (lower) for (char& c : r) c = (char)std::tolower((unsigned char)c);
        return acc + r + q;
    }
    return tonal::romanOf(m, s, bassPc);
}

void pdfVersions(const Doc& d, const Lane& l, std::string& out) {
    for (const Branch& b : l.branches) {
        if (b.lanes.empty()) continue;
        const Lane& v = b.lanes[(size_t)std::clamp(b.playedLane(), 0, (int)b.lanes.size() - 1)];
        char t[120]; std::snprintf(t, sizeof(t), "%sbars %d-%d: %s", out.empty() ? "" : ",  ", d.barAt(b.start) + 1, d.barAt(std::max(b.start, b.end - 1e-6)) + 1, v.name.c_str());
        out += t;
        pdfVersions(d, v, out);
    }
}
} // namespace

void setPaperDump(std::string* out) { g_paperDump = out; }
bool writePaperPdf(const std::string& path, std::string& err) {
    Doc& d = G.doc;
    buildIndex();
    builtVersion = 0;
    int nb = 0;
    for (int i = 0; i < (int)barIndex.size(); ++i) for (const auto& v : barIndex[(size_t)i].byLayer) if (!v.empty()) nb = i + 1;
    if (nb == 0) { err = "There are no notes to write."; return false; }
    PdfOut P;
    const float left = 36, nameW = 66, right = 559, usable = right - left - nameW;
    float y = 0;
    int pageNo = 0;
    const std::string title = d.title.empty() ? "Untitled" : d.title;
    std::string versions; pdfVersions(d, d.root, versions);
    const auto newPage = [&] {
        P.flush(); ++pageNo;
        P.text(right - 30, 820, 8, std::to_string(pageNo), 1, GRAY);
        if (pageNo == 1) {
            P.text(left, 52, 16, title, 2);
            y = 66;
            if (d.paper.noLegend) { y = 70; return; }
            if (!versions.empty()) { P.text(left, y, 8.5f, "Versions: " + versions, 1, DARKGRAY); y += 12; }
            if (d.paper.scaleList) {
                const auto sc0 = d.scalesOfBar(std::max(0, d.paper.fromBar - 1));
                const tonal::Scale s = sc0.empty() ? tonal::Scale{ 0, tonal::Maj } : sc0[0];
                std::string list;
                for (int i = 0; i < 7; ++i) list += std::to_string(i + 1) + " " + tonal::pcName(s.degree(i)) + "     ";
                P.text(left, y + 4, 11, list, 2);
                y += 18;
                P.text(left, y, 9, std::string("All of this is in ") + tonal::pcName(s.root) + " " + tonal::scaleTypeLong(s.type) + ".", 1, DARKGRAY);
                y += 14;
            } else if (d.paper.accents) {
                // the first line names THIS sheet's scale and its degrees (it used to be a fixed G# minor example)
                const auto scA = d.scalesOfBar(std::max(0, d.paper.fromBar - 1));
                const tonal::Scale sA = scA.empty() ? tonal::Scale{ 0, tonal::Maj } : scA[0];
                std::string first = "Numbers: the degree of the key over the bar, 1 = its root (" + std::string(tonal::pcName(sA.root)) + " " + tonal::scaleTypeLong(sA.type) + ":";
                for (int i = 0; i < 7; ++i) first += std::string(" ") + std::to_string(i + 1) + " " + tonal::pcName(sA.degree(i)) + (i < 6 ? "," : ")");
                first += ". The bar is cut in equal cells, left to right in time.";
                bool drums = false; for (const Layer& l : d.layers) drums = drums || l.drum;
                const char* legend[] = {
                    first.c_str(),
                    "An arrow up / down after a number: one octave above / below the octave under the channel's name (each channel's octave is set so it needs the fewest arrows).",
                    ">  over a note: the accent of the line, the note it leaps to (the widest jump in that bar).      Bold: played hard (velocity over 105), and the accents.",
                    "Grid: one cell is that long (8ths, 16ths). A line under a note or chord: it rings longer than its cell, as far as the line goes; no line, it lasts one cell or less.",
                    "A small +0.25 under a note: it starts that many beats after its cell.",
                    "[ ]  a chord, its notes top to bottom, its roman under it: I major, i minor, ° diminished, + augmented, 7 with a seventh, 5 root and fifth only, add4 plus the 4th.",
                    "Drums, one letter per hit, hits at one moment stacked: K kick, S snare, H hi-hat, Ho open hat, Tl Tm Th low, mid, high tom, Cr crash, Rd ride, Cb cowbell." };
                for (const char* line : legend) {
                    if (!drums && std::strncmp(line, "Drums", 5) == 0) continue;   // no drum line on a sheet without drums
                    P.text(left, y, 7.5f, line, 1, DARKGRAY); y += 10.5f;
                }
                y += 2;
            }
            y += 4;
        } else y = 36;
    };
    newPage();
    tonal::Scale prevScale{ -1, 0 };
    double prevBpm = -1; int prevNum = 0, prevDen = 0;
    std::vector<const PNote*> v;
    // A cell holding several onsets gets room for them, so nothing is printed over anything.
    std::vector<float> barCell((size_t)nb, 14.f);
    for (int b = 0; b < nb; ++b) {
        const int g = d.gridOfBar(b);
        int most = 1;
        if (b < (int)barIndex.size()) for (int li = 0; li < (int)barIndex[(size_t)b].byLayer.size(); ++li) for (int c = 0; c < g; ++c) {
            if (li < (int)d.layers.size() && b < d.layers[(size_t)li].paperFrom - 1) break;   // not written here: takes no room
            cellNotes(b, li, c, g, v);
            int groups = 0; double lastOn = -1e9;
            for (const PNote* n : v) { if (n->start - lastOn >= 1.0 / 14.0) ++groups; lastOn = n->start; }
            most = std::max(most, groups);
        }
        barCell[(size_t)b] = std::min(std::max(14.f, 13.f * most), 461.f / (float)g);
    }
    const int first = std::clamp(d.paper.fromBar - 1, 0, nb - 1);
    if (d.paper.toBar > 0) nb = std::min(nb, d.paper.toBar);
    int bar = first;
    while (bar < nb) {
        float used = 0; int last = bar;
        const auto changes = [&](int b) {   // a new scale or tempo starts at bar b
            if (b <= 0) return false;
            const auto s0 = d.scalesOfBar(b - 1), s1 = d.scalesOfBar(b);
            const double t0 = d.paperBpmAt(b - 1) > 0 ? d.paperBpmAt(b - 1) : d.bpmAt(d.bars()[(size_t)b - 1].start);
            const double t1 = d.paperBpmAt(b) > 0 ? d.paperBpmAt(b) : d.bpmAt(d.bars()[(size_t)b].start);
            return s0 != s1 || std::fabs(t0 - t1) > 1e-6;
        };
        while (last < nb) {
            const int g = d.gridOfBar(last); const float w = g * barCell[(size_t)last] + 5;
            if (last > bar && used + w > usable) break;
            if (last > bar && d.paper.breakAtChange && changes(last)) break;
            used += w; ++last;
        }
        if (d.paper.breakAtChange && changes(bar) && bar > first) y += 10;   // a little air before a new part
        std::vector<int> rows; std::vector<float> rh;
        for (int li = 0; li < (int)d.layers.size(); ++li) {
            if (d.layers[(size_t)li].hidden) continue;
            bool any = false; int stack = 1;
            for (int b = bar; b < last; ++b) {
                if (b < d.layers[(size_t)li].paperFrom - 1) continue;
                if (b < (int)barIndex.size() && li < (int)barIndex[(size_t)b].byLayer.size() && !barIndex[(size_t)b].byLayer[(size_t)li].empty()) any = true;
                stack = std::max(stack, maxStack(b, li, d.gridOfBar(b)));
            }
            const bool chords = stack >= 2 && !d.layers[(size_t)li].drum;   // room under the stack for its roman
            if (any) { rows.push_back(li); rh.push_back(std::max(22.f, stack * 9.5f + 13.f + (chords ? 10.f : 0.f))); }
        }
        const bool GR = d.paper.graphs;
        std::vector<float> sh(rows.size(), 0.f);
        for (size_t r = 0; r < rows.size(); ++r) if (GR && !d.layers[(size_t)rows[r]].drum) { sh[r] = 24.f; if (r == 0) rh[r] = std::max(rh[r], 40.f); }
        std::vector<std::vector<std::pair<float, float>>> pts(rows.size());   // the graph: x of each chord or note, its pull
        std::vector<float> stripTop(rows.size(), 0.f);
        float h = 24; for (size_t r = 0; r < rh.size(); ++r) h += rh[r] + sh[r];
        if (y + h + 8 > 806) newPage();
        float x = left + nameW;
        float ry = y + 24;
        for (size_t r = 0; r < rows.size(); ++r) {
            const Layer& l = d.layers[(size_t)rows[r]];
            P.line(left, ry + 2, left, ry + rh[r] - 2, 2.f, kInk);
            std::string nm = l.name; if (nm.size() > 15) nm = nm.substr(0, 14) + ".";
            P.text(left + 5, ry + 10, 8, nm, 2);
            char oc[16]; std::snprintf(oc, sizeof(oc), "oct %d", l.baseOctave); P.text(left + 5, ry + 18, 6, oc, 1, GRAY);
            if (GR && r == 0) {   // the tempo and the grid of this line's first bar, under the octave
                const Bar& b0 = d.bars()[(size_t)bar]; const double pb0 = d.paperBpmAt(bar);
                char t[48]; std::snprintf(t, sizeof(t), "%.0f BPM", pb0 > 0 ? pb0 : d.bpmAt(b0.start)); P.text(left + 5, ry + 26, 6, t, 1, GRAY);
                const double cl = b0.beats / d.gridOfBar(bar);
                P.text(left + 5, ry + 33, 6, std::fabs(cl - .5) < 1e-6 ? std::string("grid 8ths") : std::fabs(cl - .25) < 1e-6 ? std::string("grid 16ths") : std::fabs(cl - 1) < 1e-6 ? std::string("grid 4ths") : "grid " + std::to_string(d.gridOfBar(bar)), 1, GRAY);
            }
            if (sh[r] > 0) {   // the graph's scale: 1 far from home, 0 home
                const float st = ry + rh[r] + 3, sb = ry + rh[r] + sh[r] - 3;
                P.text(left + nameW - 12, st + 2, 5.5f, "1", 1, GRAY); P.text(left + nameW - 12, sb + 2, 5.5f, "0", 1, GRAY);
                P.text(left + 5, (st + sb) * 0.5f + 2, 5.5f, "pull", 1, GRAY);
            }
            ry += rh[r] + sh[r];
        }
        for (int b = bar; b < last; ++b) {
            const Bar& br = d.bars()[(size_t)b];
            const int grid = d.gridOfBar(b);
            const float cw = barCell[(size_t)b];
            const auto scales = d.scalesOfBar(b);
            const tonal::Scale sc = scales.empty() ? tonal::Scale{ 0, tonal::Maj } : scales[0];
            const double pb = d.paperBpmAt(b), bpm = pb > 0.0 ? pb : d.bpmAt(br.start);
            P.text(x, y + 8, 7, std::to_string(b + 1 - first), 1, GRAY);
            const auto longName = [](const tonal::Scale& s) { return std::string(tonal::pcName(s.root)) + " " + tonal::scaleTypeLong(s.type); };
            if (sc != prevScale && !d.paper.scaleList) { std::string nm = longName(sc); if (scales.size() > 1) nm += " | " + longName(scales[1]); P.text(x + 14, y + 8, 9, nm, 2); }
            std::string small; char tb[48];
            const bool lineStart = b == bar;
            if ((bpm != prevBpm && !(GR && lineStart)) || (d.paper.bpmEveryBar && !GR)) { std::snprintf(tb, sizeof(tb), pb > 0.0 ? "%.0f BPM (paper)  " : "%.0f BPM  ", bpm); small += tb; }
            if (br.num != prevNum || br.den != prevDen) { std::snprintf(tb, sizeof(tb), "%d/%d", br.num, br.den); small += tb; }
            if (!GR || (!lineStart && b > 0 && d.gridOfBar(b - 1) != grid)) {   // what one cell is worth (with graphs: under the octave, here only when it changes)
                const double cl = br.beats / grid; const char* nm = nullptr;
                if (std::fabs(cl - 1.0) < 1e-6) nm = "quarters"; else if (std::fabs(cl - 0.5) < 1e-6) nm = "8ths";
                else if (std::fabs(cl - 0.25) < 1e-6) nm = "16ths"; else if (std::fabs(cl - 1.0 / 3) < 1e-6) nm = "8th triplets";
                else if (std::fabs(cl - 1.0 / 6) < 1e-6) nm = "16th triplets"; else if (std::fabs(cl - 2.0) < 1e-6) nm = "halves";
                if (nm) std::snprintf(tb, sizeof(tb), "%sgrid: %s", small.empty() ? "" : "  ", nm); else std::snprintf(tb, sizeof(tb), "%sgrid: %d cells", small.empty() ? "" : "  ", grid);
                small += tb;
            }
            if (!small.empty()) P.text(x, y + 18, 6.5f, small, 1, GRAY);
            prevScale = sc; prevBpm = bpm; prevNum = br.num; prevDen = br.den;
            float yy = y + 24;
            for (size_t r = 0; r < rows.size(); ++r) {
                const int li = rows[r]; const Layer& l = d.layers[(size_t)li];
                P.line(x, yy + rh[r] - 1, x + grid * cw, yy + rh[r] - 1, 0.3f, Color{ 110, 110, 110, 255 });
                stripTop[r] = yy + rh[r];
                if (b < l.paperFrom - 1) { yy += rh[r] + sh[r]; continue; }   // not written here yet
                // The accent: in a line, the note reached by the widest leap.
                const PNote* accent = nullptr;
                if (d.paper.accents && !l.drum && b < (int)barIndex.size() && li < (int)barIndex[(size_t)b].byLayer.size()) {
                    std::vector<const PNote*> line;
                    for (const PNote& n : barIndex[(size_t)b].byLayer[(size_t)li]) {
                        if (!line.empty() && n.start - line.back()->start < 1.0 / 14.0) { if (n.pitch > line.back()->pitch) line.back() = &n; }
                        else line.push_back(&n);
                    }
                    if (line.size() >= 2 && line.size() <= 6) {
                        int best = 0;
                        for (size_t k = 1; k < line.size(); ++k) {
                            const int leap = std::abs(line[k]->pitch - line[k - 1]->pitch);
                            if (leap > best) { best = leap; accent = line[k]; }
                        }
                        if (best < 3) accent = nullptr;   // steps only: nothing stands out
                    }
                }
                for (int c = 0; c < grid; ++c) {
                    cellNotes(b, li, c, grid, v);
                    if (v.empty()) continue;
                    std::vector<std::vector<const PNote*>> groups;
                    for (const PNote* n : v) { if (!groups.empty() && n->start - groups.back().back()->start < 1.0 / 14.0) groups.back().push_back(n); else groups.push_back({ n }); }
                    const float sw = cw / (float)groups.size();
                    for (size_t gi = 0; gi < groups.size(); ++gi) {
                        auto g = groups[gi];
                        std::sort(g.begin(), g.end(), [](const PNote* p, const PNote* q) { return p->pitch > q->pitch; });
                        float ty = yy + std::max(9.f, (rh[r] - (g.size() >= 2 && !l.drum ? 10.f : 0.f) - g.size() * 9.5f) * 0.5f + 7.f);
                        const float fs = groups.size() > 1 ? 6.5f : 8.f;
                        tonal::Mask m = 0;
                        for (const PNote* n : g) m |= (tonal::Mask)(1u << (n->pitch % 12));
                        if (sh[r] > 0) {   // its point on the graph: right under it
                            static tonal::Scale tsc{ -1, 0 }; static tonal::Tension T;
                            if (tsc != sc) { T = tonal::Tension(tonal::makeProfile(sc, false)); tsc = sc; }
                            const int n = tonal::countBits(m); const double lo = T.lo[(size_t)n], hi = T.hi[(size_t)n];
                            const double off0 = g.front()->start - cellStart(b, c);
                            const float px = x + c * cw + sw * (gi + 0.5f) + (groups.size() == 1 ? std::clamp((float)(off0 / cellLen(b)) * cw, -cw * 0.5f, cw * 0.5f) : 0.f);
                            pts[r].push_back({ px, hi > lo ? (float)((tonal::rawDistance(m, T.k) - lo) / (hi - lo)) : 0.f });
                        }
                        m = 0;
                        for (const PNote* n : g) {
                            m |= (tonal::Mask)(1u << (n->pitch % 12));
                            const int oct = floorDiv(n->pitch - basePitch(l, sc), 12);
                            std::string t = l.drum ? drumLetter(n->pitch) : tonal::degreeLabel(n->pitch % 12, sc);
                            if (scales.size() > 1 && !l.drum) t += "|" + tonal::degreeLabel(n->pitch % 12, scales[1]);
                            const double off = n->start - cellStart(b, c);
                            const float cx = x + c * cw + sw * (gi + 0.5f) + (groups.size() == 1 ? std::clamp((float)(off / cellLen(b)) * cw, -cw * 0.5f, cw * 0.5f) : 0.f);
                            const float tw = PdfOut::width(t, fs);
                            const bool acc = accent && n->start == accent->start && n->pitch == accent->pitch;
                            P.text(cx - tw * 0.5f, ty, fs, t, (n->vel > 105 || acc) ? 2 : 1);
                            if (acc) { P.line(cx - 3.5f, ty - fs - 5.5f, cx + 3.5f, ty - fs - 3.5f, 0.8f, kInk); P.line(cx + 3.5f, ty - fs - 3.5f, cx - 3.5f, ty - fs - 1.5f, 0.8f, kInk); }   // >
                            if (!l.drum && oct != 0) { std::string ar; for (int o = 0; o < std::abs(oct) && o < 3; ++o) ar.push_back(oct > 0 ? '\xAD' : '\xAF'); P.cur += ""; char bb[80]; std::snprintf(bb, sizeof(bb), "BT /F3 %.1f Tf 0 0 0 rg %.2f %.2f Td (", fs - 1.5f, cx + tw * 0.5f, 842.f - ty); P.cur += bb; P.cur += ar; P.cur += ") Tj ET\n"; }
                            if (std::fabs(off) > 0.03 && groups.size() == 1 && g.size() == 1) { char ob[16]; std::snprintf(ob, sizeof(ob), "%+.2f", off); P.text(cx - 6, ty + 5.5f, 4.5f, ob, 1, Color{ 110, 110, 110, 255 }); }
                            ty += 9.5f;
                        }
                        if (g_paperDump) {
                            const std::string tab(1, '\t');
                            *g_paperDump += std::to_string(b + 1) + tab + l.name + tab + std::to_string(g.front()->start - d.bars()[(size_t)b].start) + tab;
                            for (const PNote* n : g) {
                                const int o = l.drum ? 0 : floorDiv(n->pitch - basePitch(l, sc), 12);
                                const double off = n->start - cellStart(b, c);
                                const bool shown = std::fabs(off) > 0.03 && groups.size() == 1 && g.size() == 1;
                                char e[96]; std::snprintf(e, sizeof(e), "%d=%s%+d@c%d/%d%+.2f~%.3f;oct%d ", n->pitch, (l.drum ? drumLetter(n->pitch) : tonal::degreeLabel(n->pitch % 12, sc)).c_str(), o, c, grid, shown ? off : 0.0, n->len, l.baseOctave);
                                *g_paperDump += e;
                            }
                            *g_paperDump += tab + (g.size() >= 2 && !l.drum && tonal::countBits(m) >= 2 ? chordRoman(m, g.back()->pitch % 12, sc) : std::string()) + tab + sc.name() + std::string(1, '\n');
                        }
                        if (g.size() >= 2 && !l.drum && tonal::countBits(m) >= 2) {   // an octave doubling is no chord
                            // [ ] around the stack, the roman under it
                            const float top = yy + std::max(9.f, (rh[r] - 10.f - g.size() * 9.5f) * 0.5f + 7.f) - fs + 0.5f;
                            const float bot = top + g.size() * 9.5f + 1.f;
                            const double off0 = g.front()->start - cellStart(b, c);   // where its notes were written
                            const float cxm = x + c * cw + sw * (gi + 0.5f) + (groups.size() == 1 ? std::clamp((float)(off0 / cellLen(b)) * cw, -cw * 0.5f, cw * 0.5f) : 0.f);
                            float wmax = 0; for (const PNote* n : g) wmax = std::max(wmax, PdfOut::width(tonal::degreeLabel(n->pitch % 12, sc), fs) + 6.f);
                            const float bl = cxm - wmax * 0.5f - 2.5f, br = cxm + wmax * 0.5f + 2.5f;
                            P.line(bl, top, bl, bot, 0.6f, kInk); P.line(bl, top, bl + 2, top, 0.6f, kInk); P.line(bl, bot, bl + 2, bot, 0.6f, kInk);
                            P.line(br, top, br, bot, 0.6f, kInk); P.line(br, top, br - 2, top, 0.6f, kInk); P.line(br, bot, br - 2, bot, 0.6f, kInk);
                            // The roman as it is printed in books: the numeral, then its quality raised and small
                            // (vii°, V⁷, III⁺), an added note small after it on the line (V add4).
                            const std::string rn = chordRoman(m, g.back()->pitch % 12, sc);
                            const float rf = groups.size() > 1 ? 5.5f : 6.5f, sf = rf * 0.72f;
                            size_t k = 0; while (k < rn.size() && std::strchr("#bIViv", rn[k])) ++k;
                            const std::string base = rn.substr(0, k), rest = rn.substr(k);
                            const size_t sp = rest.find(' ');
                            std::string sup = rest.substr(0, sp), add = sp == std::string::npos ? std::string() : rest.substr(sp);
                            if (!sup.empty() && (sup[0] == '5' || sup[0] == 'b')) { add = sup + add; sup.clear(); }   // a power chord: V5 on the line
                            if (!sup.empty() && sup[0] == 'o') sup = "°" + sup.substr(1);          // a real degree sign (WinAnsi)
                            const auto wHB = [](const std::string& t, float z) { float w = 0; for (char ch : t) w += (ch == 'i' ? .28f : ch == 'I' ? .28f : ch == 'v' ? .56f : ch == 'V' ? .67f : ch == 'b' ? .61f : .56f) * z; return w; };   // Helvetica-Bold widths
                            const float wB = wHB(base, rf), wS = sup.empty() ? 0.f : PdfOut::width(sup, sf) + 0.4f, wA = PdfOut::width(add, sf);
                            float rx = cxm - (wB + wS + wA) * 0.5f;
                            P.text(rx, bot + 7.5f, rf, base, 2); rx += wB + 0.3f;
                            if (!sup.empty()) { P.text(rx, bot + 7.5f - rf * 0.42f, sf, sup, 2); rx += wS; }
                            if (!add.empty()) P.text(rx, bot + 7.5f, add[0] == ' ' ? sf : rf, add, add[0] == ' ' ? 1 : 2);
                        }
                    }
                    const PNote* longest = v.front();
                    for (const PNote* n : v) if (n->len > longest->len) longest = n;
                    if (longest->len > cellLen(b) * 1.4) P.line(x + c * cw + cw * 0.6f, yy + rh[r] - 3, std::min(x + (c + (float)(longest->len / cellLen(b))) * cw, x + grid * cw), yy + rh[r] - 3, 0.6f, kInk);
                }
                yy += rh[r] + sh[r];
            }
            P.line(x + grid * cw + 2, y + 12, x + grid * cw + 2, y + h, 0.7f, Color{ 90, 90, 90, 255 });
            x += grid * cw + 5;
        }
        for (size_t r = 0; r < rows.size(); ++r) {   // the graphs under the voices
            if (sh[r] <= 0 || pts[r].empty()) continue;
            const float st = stripTop[r] + 3, sb = stripTop[r] + sh[r] - 3;
            P.line(left + nameW, sb, x - 5, sb, 0.25f, Color{ 190, 190, 190, 255 });
            P.line(left + nameW, st, x - 5, st, 0.25f, Color{ 225, 225, 225, 255 });
            for (size_t i = 0; i < pts[r].size(); ++i) {
                const float px = pts[r][i].first, py = sb - (sb - st) * std::clamp(pts[r][i].second, 0.f, 1.f);
                if (i) P.line(pts[r][i - 1].first, sb - (sb - st) * std::clamp(pts[r][i - 1].second, 0.f, 1.f), px, py, 0.6f, kInk);
                P.line(px - 1.f, py, px + 1.f, py, 2.f, kInk);
            }
        }
        y += h + 10;
        bar = last;
    }
    P.flush();
    // Objects: 1 catalog, 2 pages, 3-5 fonts, then a content and a page per page.
    std::vector<std::string> obj;
    std::string kids;
    for (size_t i = 0; i < P.pages.size(); ++i) kids += std::to_string(7 + i * 2) + " 0 R ";
    obj.push_back("<< /Type /Catalog /Pages 2 0 R >>");
    obj.push_back("<< /Type /Pages /Count " + std::to_string(P.pages.size()) + " /Kids [" + kids + "] >>");
    obj.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    obj.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
    obj.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Symbol >>");
    for (size_t i = 0; i < P.pages.size(); ++i) {
        obj.push_back("<< /Length " + std::to_string(P.pages[i].size()) + " >>\nstream\n" + P.pages[i] + "endstream");
        obj.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Resources << /Font << /F1 3 0 R /F2 4 0 R /F3 5 0 R >> >> /Contents " + std::to_string(6 + i * 2) + " 0 R >>");
    }
    std::string out = "%PDF-1.4\n";
    std::vector<size_t> at;
    for (size_t i = 0; i < obj.size(); ++i) { at.push_back(out.size()); out += std::to_string(i + 1) + " 0 obj\n" + obj[i] + "\nendobj\n"; }
    const size_t xref = out.size();
    out += "xref\n0 " + std::to_string(obj.size() + 1) + "\n0000000000 65535 f \n";
    for (size_t a : at) { char b[24]; std::snprintf(b, sizeof(b), "%010zu 00000 n \n", a); out += b; }
    out += "trailer\n<< /Size " + std::to_string(obj.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    std::ofstream f(std::filesystem::u8path(path), std::ios::binary);
    if (!f) { err = "Could not write the PDF. Is it open in another program?"; return false; }
    f.write(out.data(), (std::streamsize)out.size());
    return f.good();
}
void exportPaperPdf() {
    const std::string p = os::saveFile(G.doc.title.empty() ? "paper.pdf" : G.doc.title + ".pdf", "PDF document (*.pdf)\0*.pdf\0", "pdf", "Export paper as PDF");
    if (p.empty()) return;
    std::string err;
    if (writePaperPdf(p, err)) { G.lastPdf = p; say("PDF stored at " + p, 8.0); }
    else say(err, 8.0);
}
