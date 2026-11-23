// Channels.cpp -- the channel bar. Each row keeps three separate things apart:
//   E  edit: this channel appears and can be changed (it never mutes the others)
//   M/S and the fader: whether and how loud it plays
//   H  hide: temporarily out of sight
#include "App.h"
#include <algorithm>
#include <cmath>
#include <map>

using namespace ui;
using namespace med;

namespace {
float scrollList = 0;
struct Fade { float target, speed; };
std::map<int, Fade> fades;

std::string routeText(const Layer& l) {
    std::string engine = "Main";
    for (int i = 0; G.link && i < G.link->routeCount; ++i)
        if (G.link->routes[i].group == l.group) engine = G.link->routes[i].engine;
    return engine + "  ch " + std::to_string(l.channel + 1);
}
} // namespace

// A channel's level moves over about two seconds, then stays.
static void runFades() {
    const float dt = GetFrameTime();
    for (auto it = fades.begin(); it != fades.end();) {
        if (it->first >= (int)G.doc.layers.size()) { it = fades.erase(it); continue; }
        Layer& l = G.doc.layers[(size_t)it->first];
        const float step = it->second.speed * dt;
        if (std::fabs(l.gain - it->second.target) <= step) {
            l.gain = it->second.target;
            setChannelVolumeFor(it->first);
            it = fades.erase(it);
            G.dirty = true;
            continue;
        }
        l.gain += l.gain < it->second.target ? step : -step;
        setChannelVolumeFor(it->first);
        ++it;
    }
}

std::vector<Item> layerMenu(int i) {
    std::vector<Item> items;
    if (i < 0 || i >= (int)G.doc.layers.size()) return items;
    const Layer& l = G.doc.layers[(size_t)i];
    items.push_back(Item("Work only on this channel", [i] { for (int k = 0; k < (int)G.doc.layers.size(); ++k) G.doc.layers[(size_t)k].editing = k == i; G.activeLayer = i; ++G.version; }));
    items.push_back(Item("Hear only this channel", [i] { for (int k = 0; k < (int)G.doc.layers.size(); ++k) G.doc.layers[(size_t)k].solo = k == i; ++G.version; }));
    items.push_back(Item("Select all its notes", [i] {
        G.doc.clearSelection();
        G.doc.forEachLane([i](Lane& x) { for (Note& n : x.notes) if (n.layer == i) n.sel = true; });
    }));
    items.push_back(Item(l.gain > 0.01f ? "Fade out" : "Fade in", [i] {
        const float now = G.doc.layers[(size_t)i].gain;
        fades[i] = { now > 0.01f ? 0.0f : 1.0f, 0.5f };
    }));
    items.push_back(Item::sep());
    items.push_back(Item("Sound...", [i] { openProgramPicker(i); }));
    items.push_back(Item("Send to engine...", [i] { openRoutePicker(i); }));
    items.push_back(Item("Rename...", [i] { G.modal = App::Modal::Rename; G.modalLayer = i; G.modalLane = -1; G.modalText = G.doc.layers[(size_t)i].name; }));
    items.push_back(Item::sep());
    items.push_back(Item("Delete channel and its notes", [i] { snapshot(); G.doc.removeLayer(i); G.activeLayer = 0; changed(); }));
    return items;
}

void drawChannels(Rectangle area) {
    runFades();
    Doc& d = G.doc;
    DrawRectangleRec(area, T.panel);
    DrawLineEx(Vector2{ area.x + area.width, area.y }, Vector2{ area.x + area.width, area.y + area.height }, 1.f, T.line);

    // Header: everything at once
    text("Channels", area.x + 12, area.y + 7, 15, T.text, -1, true);
    float bx = area.x + area.width - 8;
    const auto head = [&](float w, const char* label, const char* tip) {
        bx -= w;
        const Rectangle r{ bx, area.y + 5, w, 22 };
        const bool c = button(r, label, false, T.accent, 12);
        hoverTip(r, tip);
        bx -= 4;
        return c;
    };
    if (head(44, "+ new", "A new empty channel")) {
        snapshot();
        G.activeLayer = d.addLayer("Channel " + std::to_string(d.layers.size() + 1), 0, false);
        d.routeLayer(G.activeLayer, G.routes.empty() ? 16 : G.routes.front().channels);
        changed();
    }
    if (head(34, "clear", "Stop all mute and solo: everything plays")) { for (Layer& l : d.layers) { l.mute = false; l.solo = false; } ++G.version; }
    if (head(30, "all", "Work on all channels")) { for (Layer& l : d.layers) l.editing = true; ++G.version; }

    const Rectangle list{ area.x, area.y + 32, area.width, area.height - 32 };
    const float rowH = 62;
    scrollArea(list, scrollList, rowH * (float)d.layers.size() + 8);
    BeginScissorMode((int)list.x, (int)list.y, (int)list.width, (int)list.height);
    for (int i = 0; i < (int)d.layers.size(); ++i) {
        Layer& l = d.layers[(size_t)i];
        const float y = list.y + 4 + i * rowH - scrollList;
        if (y + rowH < list.y || y > list.y + list.height) continue;
        const Rectangle row{ area.x + 6, y, area.width - 12, rowH - 4 };
        const bool active = G.activeLayer == i;
        DrawRectangleRec(row, active ? rgb(38, 44, 56) : l.editing ? T.panel2 : rgb(28, 29, 33));
        const Color col = fromU32(l.color);
        DrawRectangleRec(Rectangle{ row.x, row.y, 4, row.height }, l.hidden ? alpha(col, 0.25f) : col);
        // Activity
        if (G.player.layerSounding(i)) DrawCircleV(Vector2{ row.x + row.width - 10, row.y + 11 }, 4.5f, T.good);

        const Rectangle nameR{ row.x + 15, row.y + 2, row.width - 116, 20 };
        textFit(l.name, nameR, 14, l.editing ? T.text : T.dim, -1, true);
        const Rectangle subR{ row.x + 15, row.y + 21, row.width - 28, 15 };
        const std::string sound = l.drum ? "Drums" : gmName(l.program);
        textFit(sound + "   " + routeText(l), subR, 12.f, T.dim);

        if (pressed(Rectangle{ row.x + 12, row.y, row.width - 112, 36 })) { G.activeLayer = i; consumeClick(); }
        if (pressed(row, MOUSE_BUTTON_RIGHT)) { openMenu(layerMenu(i), mouse().x, mouse().y); consumeClick(); }

        // E M S H
        const float bw = 22, by = row.y + 3;
        float x = row.x + row.width - 18 - 4 * (bw + 2) + 6;
        const auto btn = [&](const char* t, bool on, Color c, const char* tip) {
            const Rectangle r{ x, by, bw, 18 };
            const bool clicked = iconToggle(r, t, on, c);
            hoverTip(r, tip);
            x += bw + 2;
            return clicked;
        };
        if (btn("E", l.editing, T.good, "Edit: it appears and can be changed.\nDoes not mute anything.")) { l.editing = !l.editing; ++G.version; }
        if (btn("M", l.mute, T.bad, "Mute")) { l.mute = !l.mute; G.dirty = true; }
        if (btn("S", l.solo, T.accent, "Solo")) { l.solo = !l.solo; G.dirty = true; }
        if (btn("H", l.hidden, T.blue, "Hide for now. It still plays.")) { l.hidden = !l.hidden; ++G.version; }

        // Fader + fade
        const Rectangle fader{ row.x + 15, row.y + 39, row.width - 72, 14 };
        float g = l.gain;
        if (slider(1000 + i, fader, g, 0.0f, 1.5f)) { l.gain = g; fades.erase(i); setChannelVolumeFor(i); G.dirty = true; }
        const Rectangle fadeR{ row.x + row.width - 50, row.y + 37, 44, 18 };
        const bool fading = fades.count(i) != 0;
        if (button(fadeR, l.gain > 0.01f ? "fade" : "back", fading, T.accent, 11)) fades[i] = { l.gain > 0.01f ? 0.0f : 1.0f, 0.5f };
        hoverTip(fadeR, "Fade this channel out or back in, over two seconds");
    }
    EndScissorMode();
    if (d.layers.empty()) text("No channels yet", area.x + area.width * 0.5f, list.y + 30, 15, T.faint, 0);
}


// ── Versions: the song's parallel blocks as a tree, like branches in source control ──
namespace {
float scrollVersions = 0;
void selectVariant(Branch& b, int v) { b.listenLane = v; ++G.version; G.dirty = true; }
std::vector<Item> variantMenu(int bid, int v) {
    std::vector<Item> items;
    Branch* b = G.doc.findBranch(bid);
    if (!b || v >= (int)b->lanes.size()) return items;
    const int laneId = b->lanes[(size_t)v].id;
    items.push_back(Item("Listen to this version", [bid, v] { if (Branch* x = G.doc.findBranch(bid)) selectVariant(*x, v); }));
    items.push_back(Item("Use it for .mid export", [bid, v] { snapshot(); if (Branch* x = G.doc.findBranch(bid)) { x->exportLane = v; changed(); } }));
    items.push_back(Item::sep());
    items.push_back(Item("Add a version", [bid] { snapshot(); if (Branch* x = G.doc.findBranch(bid)) { G.doc.addVariant(*x); changed(); } }));
    items.push_back(Item("Duplicate this version", [bid, v] { snapshot(); if (Branch* x = G.doc.findBranch(bid)) { G.doc.duplicateVariant(*x, v); changed(); } }));
    items.push_back(Item("Rename...", [laneId] { if (Lane* l = G.doc.findLane(laneId)) { G.modal = App::Modal::Rename; G.modalLane = laneId; G.modalText = l->name; } }));
    if (b->lanes.size() > 1) {
        std::vector<Item> into;
        for (int k = 0; k < (int)b->lanes.size(); ++k)
            if (k != v) into.push_back(Item(b->lanes[(size_t)k].name, [bid, v, k] { snapshot(); G.doc.mergeVariant(bid, v, k); changed(); }));
        items.push_back(Item("Merge into", std::move(into)));
    }
    items.push_back(Item::sep());
    items.push_back(Item("Keep only this one", [bid, v] { snapshot(); G.doc.collapseBranch(bid, v); changed(); }));
    items.push_back(Item("Remove this version", [bid, v] { snapshot(); if (Branch* x = G.doc.findBranch(bid)) { G.doc.removeVariant(*x, v); changed(); } }, "", b->lanes.size() > 1));
    return items;
}
} // namespace

void drawVersions(Rectangle area) {
    Doc& d = G.doc;
    DrawRectangleRec(area, T.panel);
    DrawLineEx(Vector2{ area.x + area.width, area.y }, Vector2{ area.x + area.width, area.y + area.height }, 1.f, T.line);
    text("Versions", area.x + 12, area.y + 7, 15, T.text, -1, true);
    const float pos = (float)d.secToBeat(G.player.positionSec());
    if (button(Rectangle{ area.x + area.width - 88, area.y + 5, 80, 22 }, "New block", false, T.accent, 12)) {
        snapshot();
        const Bar b = d.bars()[(size_t)d.barAt(pos)];
        d.addEmptyBlock(targetLaneRef(), b.start, b.start + b.beats);
        changed();
    }
    hoverTip(Rectangle{ area.x + area.width - 88, area.y + 5, 80, 22 }, "Two empty versions on the bar at the playhead");
    const Rectangle list{ area.x, area.y + 32, area.width, area.height - 32 };
    struct Row { Branch* block; Lane* lane; int v, depth; };
    std::vector<Row> rows;
    std::function<void(Lane&, int)> walk = [&](Lane& l, int depth) {
        for (Branch& b : l.branches) {
            rows.push_back({ &b, nullptr, -1, depth });
            for (int v = 0; v < (int)b.lanes.size(); ++v) {
                rows.push_back({ &b, &b.lanes[(size_t)v], v, depth + 1 });
                walk(b.lanes[(size_t)v], depth + 2);
            }
        }
    };
    walk(d.root, 1);
    const float rowH = 26;
    scrollArea(list, scrollVersions, rowH * (float)(rows.size() + 1) + 8);
    BeginScissorMode((int)list.x, (int)list.y, (int)list.width, (int)list.height);
    float y = list.y + 2 - scrollVersions;
    text("main", area.x + 14, y + 5, 13, T.text, -1, true);
    text(std::to_string(d.root.notes.size()) + " notes", area.x + area.width - 12, y + 6, 12, T.dim, 1);
    y += rowH;
    if (rows.empty()) {
        text("No parallel versions yet.", area.x + 14, y + 8, 13, T.dim);
        text("Select notes and press P, or use New block.", area.x + 14, y + 28, 12, T.faint);
    }
    for (const Row& r : rows) {
        const float x = area.x + 6 + r.depth * 12.f;
        const Rectangle rr{ area.x + 2, y, area.width - 6, rowH - 1 };
        if (over(rr) && over(list)) DrawRectangleRec(rr, T.panel2);
        DrawLineEx(Vector2{ x - 7, y }, Vector2{ x - 7, y + rowH }, 1.f, T.line);
        if (!r.lane) {
            const int b0 = d.barAt(r.block->start) + 1, b1 = d.barAt(std::max(r.block->start, r.block->end - 1e-6)) + 1;
            char b[48];
            if (b0 == b1) std::snprintf(b, sizeof(b), "Bar %d", b0); else std::snprintf(b, sizeof(b), "Bars %d\xE2\x80\x93%d", b0, b1);
            text(b, x, y + 6, 12.5f, T.dim, -1, true);
            if (pressed(rr)) { timelineFocusBeat(r.block->start); consumeClick(); }
        } else {
            const bool playing = r.block->playedLane() == r.v;
            DrawCircleV(Vector2{ x + 4, y + 13 }, 3.5f, playing ? T.accent : T.line);
            textFit(r.lane->name, Rectangle{ x + 14, y, area.x + area.width - x - 110, rowH }, 13, playing ? T.text : T.dim);
            text(std::to_string(r.lane->notes.size()), area.x + area.width - 58, y + 6, 12, T.faint, 1);
            const Rectangle mk{ area.x + area.width - 50, y + 3, 40, 19 };
            if (button(mk, "mid", r.block->exportLane == r.v, T.good, 11)) { snapshot(); r.block->exportLane = r.v; changed(); }
            hoverTip(mk, "This version goes into a stored .mid");
            if (pressed(rr)) { selectVariant(*r.block, r.v); G.targetLane = r.lane->id; timelineFocusBeat(r.block->start); consumeClick(); }
            if (pressed(rr, MOUSE_BUTTON_RIGHT)) { openMenu(variantMenu(r.block->id, r.v), mouse().x, mouse().y); consumeClick(); }
        }
        y += rowH;
    }
    EndScissorMode();
}
