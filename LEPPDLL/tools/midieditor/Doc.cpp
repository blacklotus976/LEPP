// Doc.cpp -- see Doc.h.
#include "Doc.h"
#include "GMInstrumentNames.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>

using json = nlohmann::json;
namespace fs = std::filesystem;
static fs::path P(const std::string& utf8) { return fs::u8path(utf8); }

namespace med {

const char* gmName(int program) { return kGMInstrumentNames[std::clamp(program, 0, 127)]; }
std::string pitchText(int pitch) { return std::string(tonal::pcName(pitch)) + std::to_string(pitch / 12 - 1); }

uint32_t layerColor(int index) {
    // Golden-angle hues: neighbours never look alike, however many layers there are.
    // Each trip round the wheel changes depth too, so even many layers stay apart.
    const double h = std::fmod(index * 137.508 + 18.0, 360.0) / 60.0, s = 0.42 + 0.14 * (index % 3), v = 0.92 - 0.11 * ((index / 3) % 3);
    const double c = v * s, x = c * (1.0 - std::fabs(std::fmod(h, 2.0) - 1.0)), m = v - c;
    double r = 0, g = 0, b = 0;
    switch ((int)h) { case 0: r = c; g = x; break; case 1: r = x; g = c; break; case 2: g = c; b = x; break;
                      case 3: g = x; b = c; break; case 4: r = x; b = c; break; default: r = c; b = x; break; }
    const auto byte = [&](double t) { return (uint32_t)std::lround((t + m) * 255.0); };
    return (byte(r) << 24) | (byte(g) << 16) | (byte(b) << 8) | 0xFFu;
}

void Lane::sortNotes() {
    std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
    maxLen = 0.0;
    for (const Note& n : notes) maxLen = std::max(maxLen, n.len);
}

// ── Time ─────────────────────────────────────────────────────────────────────
void Doc::rebuildTime() {
    std::stable_sort(tempo.begin(), tempo.end(), [](const TempoPt& a, const TempoPt& b) { return a.beat < b.beat; });
    std::stable_sort(meters.begin(), meters.end(), [](const MeterPt& a, const MeterPt& b) { return a.beat < b.beat; });
    if (tempo.empty() || tempo.front().beat > 0.0) tempo.insert(tempo.begin(), TempoPt{ 0.0, tempo.empty() ? 120.0 : tempo.front().bpm });
    if (meters.empty() || meters.front().beat > 0.0) meters.insert(meters.begin(), MeterPt{});
    m_time.clear();
    double sec = 0.0;
    for (size_t i = 0; i < tempo.size(); ++i) {
        if (i > 0) sec += (tempo[i].beat - tempo[i - 1].beat) * 60.0 / std::max(1.0, tempo[i - 1].bpm);
        m_time.push_back({ tempo[i].beat, sec, std::max(1.0, tempo[i].bpm) });
    }
    m_bars.clear();
    double b = 0.0;
    size_t mi = 0;
    while (b < endBeat + 64.0 && m_bars.size() < 200000) {
        while (mi + 1 < meters.size() && meters[mi + 1].beat <= b + 1e-9) ++mi;
        const MeterPt& m = meters[mi];
        Bar bar; bar.start = b; bar.num = m.num; bar.den = m.den;
        bar.beats = std::max(0.25, m.num * 4.0 / std::max(1, m.den));
        // A meter change in the middle of a bar starts a new bar there.
        if (mi + 1 < meters.size() && meters[mi + 1].beat < b + bar.beats - 1e-9) bar.beats = meters[mi + 1].beat - b;
        m_bars.push_back(bar);
        b += bar.beats;
    }
}
double Doc::beatToSec(double beat) const {
    auto it = std::upper_bound(m_time.begin(), m_time.end(), beat, [](double v, const TimeSeg& t) { return v < t.beat; });
    const TimeSeg& t = it == m_time.begin() ? m_time.front() : *(it - 1);
    return t.sec + (beat - t.beat) * 60.0 / t.bpm;
}
double Doc::secToBeat(double sec) const {
    auto it = std::upper_bound(m_time.begin(), m_time.end(), sec, [](double v, const TimeSeg& t) { return v < t.sec; });
    const TimeSeg& t = it == m_time.begin() ? m_time.front() : *(it - 1);
    return t.beat + (sec - t.sec) * t.bpm / 60.0;
}
double Doc::bpmAt(double beat) const {
    auto it = std::upper_bound(m_time.begin(), m_time.end(), beat, [](double v, const TimeSeg& t) { return v < t.beat; });
    return it == m_time.begin() ? m_time.front().bpm : (it - 1)->bpm;
}
int Doc::barAt(double beat) const {
    auto it = std::upper_bound(m_bars.begin(), m_bars.end(), beat + 1e-9, [](double v, const Bar& b) { return v < b.start; });
    return it == m_bars.begin() ? 0 : (int)(it - m_bars.begin()) - 1;
}
int Doc::gridOfBar(int bar) const {
    auto it = barProps.upper_bound(bar);
    while (it != barProps.begin()) { --it; if (it->second.grid > 0) return it->second.grid; }
    if (bar >= 0 && bar < (int)m_bars.size()) {            // sensible default: eighths
        const Bar& b = m_bars[(size_t)bar];
        return std::max(1, (int)std::lround(b.beats * 2.0));
    }
    return 8;
}
std::vector<tonal::Scale> Doc::scalesOfBar(int bar) const {
    auto it = barProps.upper_bound(bar);
    while (it != barProps.begin()) { --it; if (!it->second.scales.empty()) return it->second.scales; }
    std::vector<tonal::Scale> out;
    for (const tonal::Home& h : homes) out.push_back(h.scale);
    if (out.size() > 1) out.resize(1);
    return out;
}
void Doc::setBarBpm(int bar, double bpm) {
    if (bar < 0 || bar >= (int)m_bars.size()) return;
    const double at = m_bars[(size_t)bar].start;
    for (TempoPt& t : tempo) if (std::fabs(t.beat - at) < 1e-6) { t.bpm = bpm; rebuildTime(); return; }
    tempo.push_back({ at, bpm });
    rebuildTime();
}
void Doc::setBarMeter(int bar, int num, int den) {
    if (bar < 0 || bar >= (int)m_bars.size()) return;
    const double at = m_bars[(size_t)bar].start;
    bool done = false;
    for (MeterPt& m : meters) if (std::fabs(m.beat - at) < 1e-6) { m.num = num; m.den = den; done = true; }
    if (!done) meters.push_back({ at, num, den });
    rebuildTime();
}
void Doc::noteContentEnd() {
    double e = 0.0;
    forEachLane([&](const Lane& l) {
        for (const Note& n : l.notes) e = std::max(e, n.end());
        for (const Branch& b : l.branches) e = std::max(e, b.end);
    });
    endBeat = std::max(endBeat, e + 4.0);
    rebuildTime();
}

// ── Tree ─────────────────────────────────────────────────────────────────────
static void walk(Lane& l, const std::function<void(Lane&)>& fn) { fn(l); for (Branch& b : l.branches) for (Lane& c : b.lanes) walk(c, fn); }
static void walkC(const Lane& l, const std::function<void(const Lane&)>& fn) { fn(l); for (const Branch& b : l.branches) for (const Lane& c : b.lanes) walkC(c, fn); }
void Doc::forEachLane(const std::function<void(Lane&)>& fn) { walk(root, fn); }
void Doc::forEachLane(const std::function<void(const Lane&)>& fn) const { walkC(root, fn); }

Lane* Doc::findLane(int id) {
    Lane* found = nullptr;
    forEachLane([&](Lane& l) { if (l.id == id) found = &l; });
    return found;
}
Branch* Doc::findBranch(int id) {
    Branch* found = nullptr;
    forEachLane([&](Lane& l) { for (Branch& b : l.branches) if (b.id == id) found = &b; });
    return found;
}
Lane* Doc::parentOfBranch(int branchId) {
    Lane* found = nullptr;
    forEachLane([&](Lane& l) { for (Branch& b : l.branches) if (b.id == branchId) found = &l; });
    return found;
}
Branch* Doc::parentOfLane(int laneId) {
    Branch* found = nullptr;
    forEachLane([&](Lane& l) { for (Branch& b : l.branches) for (Lane& c : b.lanes) if (c.id == laneId) found = &b; });
    return found;
}
size_t Doc::noteCount() const {
    size_t n = 0;
    forEachLane([&](const Lane& l) { n += l.notes.size(); });
    return n;
}
Lane* Doc::playedLaneAt(double beat) {
    Lane* cur = &root;
    for (;;) {
        Lane* next = nullptr;
        for (Branch& b : cur->branches)
            if (beat >= b.start && beat < b.end && !b.lanes.empty()) next = &b.lanes[(size_t)std::clamp(b.playedLane(), 0, (int)b.lanes.size() - 1)];
        if (!next) return cur;
        cur = next;
    }
}
static void collectFrom(const Lane& l, std::vector<const Note*>& out, bool useExport) {
    for (const Note& n : l.notes) out.push_back(&n);
    for (const Branch& b : l.branches) {
        const int v = useExport ? b.exportLane : b.playedLane();
        if (v >= 0 && v < (int)b.lanes.size()) collectFrom(b.lanes[(size_t)v], out, useExport);
    }
}
void Doc::collectPlayed(std::vector<const Note*>& out, bool useExport) const {
    out.clear();
    out.reserve(noteCount());
    collectFrom(root, out, useExport);
}

// ── Layers ───────────────────────────────────────────────────────────────────
int Doc::addLayer(const std::string& name, int program, bool drum, const std::string& source) {
    Layer l;
    l.name = name; l.source = source; l.program = program; l.drum = drum;
    l.color = layerColor((int)layers.size());
    l.midiChannel = drum ? 9 : (int)layers.size() % 16;
    if (!drum && l.midiChannel == 9) l.midiChannel = 10;
    layers.push_back(std::move(l));
    return (int)layers.size() - 1;
}
void Doc::removeLayer(int index) {
    if (index < 0 || index >= (int)layers.size()) return;
    layers.erase(layers.begin() + index);
    for (auto& kv : barProps) { int& w = kv.second.writeLayer; if (w == index) w = -1; else if (w > index) --w; }
    forEachLane([&](Lane& l) {
        l.notes.erase(std::remove_if(l.notes.begin(), l.notes.end(), [&](const Note& n) { return n.layer == index; }), l.notes.end());
        for (Note& n : l.notes) if (n.layer > index) --n.layer;
    });
}
bool Doc::anySolo() const { for (const Layer& l : layers) if (l.solo) return true; return false; }
bool Doc::layerAudible(int i) const {
    if (i < 0 || i >= (int)layers.size()) return false;
    const Layer& l = layers[(size_t)i];
    return !l.mute && (!anySolo() || l.solo);
}
// Gives every sound its own engine channel. Layers with the same sound share one,
// so a 40-track orchestra still fits a 16-channel engine. Channel 1 comes last:
// on a SoundFont it also plays whatever the keyboard plays.
void Doc::autoRoute(int channelsAvailable) {
    static const int pool[15] = { 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15, 0 };
    std::map<int, int> chanOfProgram;
    int used = 0;
    for (Layer& l : layers) {
        if (l.group != 0) continue;
        if (channelsAvailable <= 1) { l.channel = 0; continue; }
        if (l.drum) { l.channel = std::min(9, channelsAvailable - 1); continue; }
        auto it = chanOfProgram.find(l.program);
        if (it != chanOfProgram.end()) { l.channel = it->second; continue; }
        int c = pool[used % 15];
        if (channelsAvailable < 16) c = used % channelsAvailable;
        ++used;
        chanOfProgram[l.program] = c;
        l.channel = c;
    }
}

// ── Notes ────────────────────────────────────────────────────────────────────
Note& Doc::addNote(Lane& lane, int pitch, int layer, double start, double len, int vel) {
    Note n;
    n.id = nextNote++;
    n.pitch = (uint8_t)std::clamp(pitch, 0, 127);
    n.layer = (uint16_t)std::max(0, layer);
    n.vel = (uint8_t)std::clamp(vel, 1, 127);
    n.start = std::max(0.0, start);
    n.len = std::max(kMinLen, len);
    auto it = std::upper_bound(lane.notes.begin(), lane.notes.end(), n.start, [](double v, const Note& x) { return v < x.start; });
    it = lane.notes.insert(it, n);
    lane.maxLen = std::max(lane.maxLen, n.len);
    if (n.end() + 4.0 > endBeat) { endBeat = n.end() + 8.0; rebuildTime(); }
    return *it;
}
void Doc::deleteSelected() {
    forEachLane([](Lane& l) {
        l.notes.erase(std::remove_if(l.notes.begin(), l.notes.end(), [](const Note& n) { return n.sel; }), l.notes.end());
    });
}
void Doc::clearSelection() { forEachLane([](Lane& l) { for (Note& n : l.notes) n.sel = false; }); }
int Doc::selectedCount() const {
    int c = 0;
    forEachLane([&](const Lane& l) { for (const Note& n : l.notes) if (n.sel) ++c; });
    return c;
}
void Doc::toChord(Lane& lane, int noteId, const std::vector<int>& offsets) {
    Note root{}; bool found = false;
    for (const Note& n : lane.notes) if (n.id == noteId) { root = n; found = true; break; }
    if (!found) return;
    for (int off : offsets) {
        if (off == 0) continue;
        Note& added = addNote(lane, root.pitch + off, root.layer, root.start, root.len, root.vel);
        added.sel = true;
    }
}
void Doc::sortAll() { forEachLane([](Lane& l) { l.sortNotes(); }); }
std::vector<Note> Doc::copySelected() const {
    std::vector<Note> out;
    forEachLane([&](const Lane& l) { for (const Note& n : l.notes) if (n.sel) out.push_back(n); });
    std::sort(out.begin(), out.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
    return out;
}
void Doc::pasteAt(Lane& lane, std::vector<Note> clip, double beat) {
    if (clip.empty()) return;
    clearSelection();
    const double first = clip.front().start;
    for (const Note& c : clip) {
        Note& n = addNote(lane, c.pitch, c.layer, beat + c.start - first, c.len, c.vel);
        n.sel = true;
    }
}
void Doc::transposeSelected(int semis) { forEachLane([&](Lane& l) { for (Note& n : l.notes) if (n.sel) n.pitch = (uint8_t)std::clamp(n.pitch + semis, 0, 127); }); }
void Doc::shiftSelected(double beats) {
    double earliest = 1e18;
    forEachLane([&](Lane& l) { for (const Note& n : l.notes) if (n.sel) earliest = std::min(earliest, n.start); });
    const double by = std::max(beats, -earliest);   // the group keeps its shape at the song's start
    forEachLane([&](Lane& l) { for (Note& n : l.notes) if (n.sel) n.start += by; l.sortNotes(); });
    noteContentEnd();
}
void Doc::lengthenSelected(double beats) { forEachLane([&](Lane& l) { for (Note& n : l.notes) if (n.sel) n.len = std::max(kMinLen, n.len + beats); l.sortNotes(); }); noteContentEnd(); }
void Doc::scaleLengthSelected(double f) { forEachLane([&](Lane& l) { for (Note& n : l.notes) if (n.sel) n.len = std::max(kMinLen, n.len * f); l.sortNotes(); }); noteContentEnd(); }
void Doc::quantizeSelected(double g) {
    if (g <= 0.0) return;
    forEachLane([&](Lane& l) { for (Note& n : l.notes) if (n.sel) n.start = std::max(0.0, std::round(n.start / g) * g); l.sortNotes(); });
    noteContentEnd();
}
void Doc::ampSelected(float amp) { forEachLane([&](Lane& l) { for (Note& n : l.notes) if (n.sel) n.amp = amp; }); }
void Doc::velocitySelected(int delta) { forEachLane([&](Lane& l) { for (Note& n : l.notes) if (n.sel) n.vel = (uint8_t)std::clamp(n.vel + delta, 1, 127); }); }
void Doc::moveSelectedToLayer(int layer) {
    if (layer >= 0 && layer < (int)layers.size()) { layers[(size_t)layer].hidden = false; layers[(size_t)layer].editing = true; }   // notes sent to a channel bring it into view
    forEachLane([&](Lane& l) { for (Note& n : l.notes) if (n.sel) n.layer = (uint16_t)layer; });
}

// ── Parallelism ──────────────────────────────────────────────────────────────
int Doc::makeParallel(Lane& lane) {
    std::vector<Note> picked;
    for (const Note& n : lane.notes) if (n.sel) picked.push_back(n);
    if (picked.empty()) return -1;
    double lo = picked.front().start, hi = picked.front().end();
    for (const Note& n : picked) { lo = std::min(lo, n.start); hi = std::max(hi, n.end()); }
    lane.notes.erase(std::remove_if(lane.notes.begin(), lane.notes.end(), [](const Note& n) { return n.sel; }), lane.notes.end());
    Branch b;
    b.id = nextBranch++;
    b.start = lo; b.end = hi;
    const bool nested = &lane != &root;
    Lane v0; v0.id = nextLane++; v0.name = nested ? lane.name + "1" : "A"; v0.notes = std::move(picked); v0.sortNotes();
    Lane v1; v1.id = nextLane++; v1.name = nested ? lane.name + "2" : "B";
    b.lanes.push_back(std::move(v0));
    b.lanes.push_back(std::move(v1));
    lane.branches.push_back(std::move(b));
    const int id = lane.branches.back().id;
    lane.sortNotes();
    return id;
}
Lane* Doc::addVariant(Branch& b, const std::string& name) {
    Lane v; v.id = nextLane++;
    const Lane* parent = parentOfBranch(b.id);
    if (!name.empty()) v.name = name;
    else if (parent && parent != &root) v.name = parent->name + std::to_string(b.lanes.size() + 1);
    else v.name = std::string(1, (char)('A' + (int)b.lanes.size() % 26));
    b.lanes.push_back(std::move(v));
    return &b.lanes.back();
}
Lane* Doc::duplicateVariant(Branch& b, int i) {
    if (i < 0 || i >= (int)b.lanes.size()) return nullptr;
    Lane copy = b.lanes[(size_t)i];
    std::function<void(Lane&)> renew = [&](Lane& l) {
        l.id = nextLane++;
        for (Note& n : l.notes) { n.id = nextNote++; n.sel = false; }
        for (Branch& x : l.branches) { x.id = nextBranch++; for (Lane& c : x.lanes) renew(c); }
    };
    renew(copy);
    copy.name += " copy";
    b.lanes.insert(b.lanes.begin() + i + 1, std::move(copy));
    return &b.lanes[(size_t)i + 1];
}
bool Doc::mergeVariant(int branchId, int from, int into) {
    Branch* b = findBranch(branchId);
    if (!b || from == into || from < 0 || into < 0 || from >= (int)b->lanes.size() || into >= (int)b->lanes.size()) return false;
    Lane& src = b->lanes[(size_t)from]; Lane& dst = b->lanes[(size_t)into];
    dst.notes.insert(dst.notes.end(), src.notes.begin(), src.notes.end());
    dst.branches.insert(dst.branches.end(), std::make_move_iterator(src.branches.begin()), std::make_move_iterator(src.branches.end()));
    dst.sortNotes();
    const int left = into > from ? into - 1 : into;
    b->lanes.erase(b->lanes.begin() + from);
    b->exportLane = std::clamp(b->exportLane == from ? left : b->exportLane > from ? b->exportLane - 1 : b->exportLane, 0, (int)b->lanes.size() - 1);
    b->listenLane = b->listenLane < 0 ? -1 : std::clamp(b->listenLane == from ? left : b->listenLane > from ? b->listenLane - 1 : b->listenLane, 0, (int)b->lanes.size() - 1);
    if (b->lanes.size() == 1) collapseBranch(branchId, 0);
    return true;
}
void Doc::settleChannel(int branchId, int layer, int choice) {
    Branch* b = findBranch(branchId);
    Lane* parent = b ? parentOfBranch(branchId) : nullptr;
    if (!b || !parent || b->lanes.size() < 2) return;
    // The chosen notes go back to the line; the channel leaves the block.
    for (int side = 0; side < 2; ++side) {
        Lane& l = b->lanes[(size_t)side];
        if (choice == side || choice == 2) for (const Note& n : l.notes) if ((int)n.layer == layer) parent->notes.push_back(n);
        l.notes.erase(std::remove_if(l.notes.begin(), l.notes.end(), [&](const Note& n) { return (int)n.layer == layer; }), l.notes.end());
    }
    parent->sortNotes();
    b = findBranch(branchId);
    bool empty = true;
    for (const Lane& l : b->lanes) if (!l.notes.empty() || !l.branches.empty()) empty = false;
    if (empty) collapseBranch(branchId, 0);
}
int Doc::addEmptyBlock(Lane& lane, double start, double end) {
    Branch b; b.id = nextBranch++; b.start = start; b.end = end;
    const bool nested = &lane != &root;
    Lane v0; v0.id = nextLane++; v0.name = nested ? lane.name + "1" : "A";
    Lane v1; v1.id = nextLane++; v1.name = nested ? lane.name + "2" : "B";
    b.lanes.push_back(std::move(v0)); b.lanes.push_back(std::move(v1));
    lane.branches.push_back(std::move(b));
    return lane.branches.back().id;
}
void Doc::removeVariant(Branch& b, int i) {
    if (i < 0 || i >= (int)b.lanes.size() || b.lanes.size() <= 1) return;
    b.lanes.erase(b.lanes.begin() + i);
    b.exportLane = std::clamp(b.exportLane > i ? b.exportLane - 1 : b.exportLane, 0, (int)b.lanes.size() - 1);
    b.listenLane = -1;
}
void Doc::collapseBranch(int branchId, int laneIndex) {
    Lane* parent = parentOfBranch(branchId);
    if (!parent) return;
    auto it = std::find_if(parent->branches.begin(), parent->branches.end(), [&](const Branch& b) { return b.id == branchId; });
    if (it == parent->branches.end() || laneIndex < 0 || laneIndex >= (int)it->lanes.size()) return;
    Lane kept = std::move(it->lanes[(size_t)laneIndex]);
    parent->branches.erase(it);
    parent->notes.insert(parent->notes.end(), kept.notes.begin(), kept.notes.end());
    for (Branch& nested : kept.branches) parent->branches.push_back(std::move(nested));
    parent->sortNotes();
}
void Doc::insertTime(double beat, double amount) {
    forEachLane([&](Lane& l) {
        for (Note& n : l.notes) if (n.start >= beat) n.start += amount;
        for (Branch& b : l.branches) {
            if (b.start >= beat) b.start += amount;
            if (b.end > beat) b.end += amount;
        }
    });
    for (TempoPt& t : tempo) if (t.beat > beat) t.beat += amount;
    for (MeterPt& m : meters) if (m.beat > beat) m.beat += amount;
    endBeat += amount;
    rebuildTime();
}

// ── Standard MIDI file: read ─────────────────────────────────────────────────
namespace {
// Track names may be in any old encoding: anything not valid UTF-8 is read as Latin-1.
std::string cleanText(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size();) {
        const unsigned char c = (unsigned char)in[i];
        int extra = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        bool ok = extra >= 0 && i + extra < in.size();
        for (int k = 1; ok && k <= extra; ++k) ok = ((unsigned char)in[i + k] & 0xC0) == 0x80;
        if (ok) {
            if (c >= 0x20) out.append(in, i, (size_t)extra + 1);
            i += (size_t)extra + 1;
        } else { out.push_back((char)(0xC0 | (c >> 6))); out.push_back((char)(0x80 | (c & 0x3F))); ++i; }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}
struct RawNote { double start, len; int key, vel, layer; };
struct Smf {
    std::vector<RawNote> notes;
    std::vector<Layer> layers;
    std::vector<TempoPt> tempo;
    std::vector<MeterPt> meters;
    int keySharps = 0; bool keyMinor = false, hasKey = false;
};

bool readSmf(const std::string& path, Smf& out, std::string& err) {
    std::ifstream f(P(path), std::ios::binary);
    if (!f) { err = "Could not open the file."; return false; }
    const std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < 14 || std::memcmp(d.data(), "MThd", 4) != 0) { err = "This is not a MIDI file."; return false; }
    const auto be16 = [&](size_t p) { return (d[p] << 8) | d[p + 1]; };
    const auto be32 = [&](size_t p) { return ((size_t)d[p] << 24) | (d[p + 1] << 16) | (d[p + 2] << 8) | d[p + 3]; };
    const int division = be16(12);
    if (division <= 0 || (division & 0x8000)) { err = "This MIDI uses SMPTE time, which is not supported."; return false; }
    const double tpq = division;
    size_t pos = 8 + be32(4);
    int trackIndex = 0;
    std::map<std::tuple<int, int, int>, int> layerOf;   // track, channel, program -> layer
    while (pos + 8 <= d.size()) {
        const bool isTrack = std::memcmp(&d[pos], "MTrk", 4) == 0;
        const size_t len = be32(pos + 4), start = pos + 8, stop = std::min(d.size(), start + len);
        pos = start + len;
        if (!isTrack) continue;
        std::string trackName, instrument;
        int program[16]; std::fill(std::begin(program), std::end(program), 0);
        // Sounding notes per channel + key, first in first out.
        std::unordered_map<int, std::vector<std::pair<uint64_t, std::pair<int, int>>>> open;   // key -> (tick, (vel, layer))
        std::vector<size_t> trackLayers;
        uint64_t tick = 0;
        uint8_t status = 0;
        size_t p = start;
        const auto vlq = [&]() { uint64_t v = 0; while (p < stop) { const uint8_t c = d[p++]; v = (v << 7) | (c & 0x7F); if (!(c & 0x80)) break; } return v; };
        const auto closeNote = [&](int ch, int key) {
            auto it = open.find((ch << 8) | key);
            if (it == open.end() || it->second.empty()) return;
            auto [onTick, info] = it->second.front();
            it->second.erase(it->second.begin());
            out.notes.push_back({ onTick / tpq, std::max(1.0 / 64.0, (double)(tick - onTick) / tpq), key, info.first, info.second });
        };
        while (p < stop) {
            tick += vlq();
            if (p >= stop) break;
            uint8_t b = d[p];
            if (b == 0xFF) {
                ++p;
                if (p >= stop) break;
                const uint8_t type = d[p++];
                const size_t mlen = (size_t)vlq();
                if (p + mlen > stop) break;
                const uint8_t* m = &d[p];
                if (type == 0x51 && mlen == 3) {
                    const int us = (m[0] << 16) | (m[1] << 8) | m[2];
                    if (us > 0) out.tempo.push_back({ tick / tpq, 60000000.0 / us });
                } else if (type == 0x58 && mlen >= 2) {
                    out.meters.push_back({ tick / tpq, std::max<int>(1, m[0]), 1 << std::min<int>(m[1], 6) });
                } else if (type == 0x59 && mlen == 2 && !out.hasKey) {
                    out.keySharps = (int8_t)m[0]; out.keyMinor = m[1] != 0; out.hasKey = true;
                } else if (type == 0x03 && trackName.empty()) trackName.assign((const char*)m, mlen);
                else if (type == 0x04 && instrument.empty()) instrument.assign((const char*)m, mlen);
                p += mlen;
                continue;
            }
            if (b == 0xF0 || b == 0xF7) { ++p; const size_t mlen = (size_t)vlq(); p += mlen; continue; }
            if (b & 0x80) { status = b; ++p; } else if (!(status & 0x80)) break;   // running status
            const int ch = status & 0x0F, type = status & 0xF0;
            if (type == 0xC0 || type == 0xD0) {
                if (p >= stop) break;
                const uint8_t v = d[p++];
                if (type == 0xC0) program[ch] = v & 0x7F;
                continue;
            }
            if (p + 1 >= stop) break;
            const int a = d[p] & 0x7F, v = d[p + 1] & 0x7F;
            p += 2;
            if (type == 0x90 && v > 0) {
                const auto k = std::make_tuple(trackIndex, ch, ch == 9 ? 0 : program[ch]);
                auto it = layerOf.find(k);
                int li;
                if (it == layerOf.end()) {
                    li = (int)out.layers.size();
                    layerOf[k] = li;
                    Layer l;
                    l.program = ch == 9 ? 0 : program[ch];
                    l.drum = ch == 9;
                    l.midiChannel = ch;
                    l.color = layerColor(li);
                    out.layers.push_back(l);
                    trackLayers.push_back((size_t)li);
                } else li = it->second;
                open[(ch << 8) | a].push_back({ tick, { v, li } });
            } else if (type == 0x80 || type == 0x90) closeNote(ch, a);
        }
        // Notes never closed end with the track.
        for (auto& kv : open) for (auto& on : kv.second)
            out.notes.push_back({ on.first / tpq, std::max(1.0 / 64.0, (double)(tick - on.first) / tpq), kv.first & 0xFF, on.second.first, on.second.second });
        // Names: the track's name, else its instrument, else the General MIDI sound.
        for (size_t li : trackLayers) {
            Layer& l = out.layers[li];
            std::string n = !trackName.empty() ? trackName : !instrument.empty() ? instrument : std::string();
            if (l.drum) { if (n.empty()) n = "Drums"; }
            else if (n.empty()) n = gmName(l.program);
            l.name = cleanText(n);
        }
        ++trackIndex;
    }
    if (out.tempo.empty()) out.tempo.push_back({ 0.0, 120.0 });
    if (out.meters.empty()) out.meters.push_back({});
    return true;
}
std::string baseName(const std::string& path) {
    std::string s = path;
    const size_t slash = s.find_last_of("/\\");
    if (slash != std::string::npos) s = s.substr(slash + 1);
    const size_t dot = s.find_last_of('.');
    if (dot != std::string::npos) s = s.substr(0, dot);
    return s;
}
tonal::Scale scaleFromKey(int sharps, bool minor) {
    static const int majorOf[15] = { 11, 6, 1, 8, 3, 10, 5, 0, 7, 2, 9, 4, 11, 6, 1 };   // -7..+7
    const int root = majorOf[std::clamp(sharps, -7, 7) + 7];
    return minor ? tonal::Scale{ (root + 9) % 12, tonal::Min } : tonal::Scale{ root, tonal::Maj };
}
} // namespace

bool Doc::scanMidi(const std::string& path, std::vector<MidiPart>& parts, double& firstBpm, std::string& err) {
    Smf smf;
    if (!readSmf(path, smf, err)) return false;
    parts.clear();
    for (const Layer& l : smf.layers) { MidiPart p; p.name = l.name; p.program = l.program; p.midiChannel = l.midiChannel; p.drum = l.drum; parts.push_back(p); }
    for (const RawNote& r : smf.notes) if (r.layer >= 0 && r.layer < (int)parts.size()) {
        MidiPart& p = parts[(size_t)r.layer]; ++p.notes; p.low = std::min(p.low, r.key); p.high = std::max(p.high, r.key);
    }
    firstBpm = smf.tempo.empty() ? 120.0 : smf.tempo.front().bpm;
    return true;
}
void Doc::routeLayer(int index, int channels) {
    if (index < 0 || index >= (int)layers.size()) return;
    Layer& l = layers[(size_t)index];
    if (l.group != 0) return;
    if (channels <= 1) { l.channel = 0; return; }
    if (l.drum) { l.channel = std::min(9, channels - 1); return; }
    std::vector<bool> taken((size_t)channels, false);
    for (int i = 0; i < (int)layers.size(); ++i) {
        const Layer& o = layers[(size_t)i];
        if (i == index || o.group != 0 || o.drum || o.channel < 0 || o.channel >= channels) continue;
        if (o.program == l.program) { l.channel = o.channel; return; }
        taken[(size_t)o.channel] = true;
    }
    static const int pool[15] = { 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 13, 14, 15, 0 };
    for (int c : pool) if (c < channels && !taken[(size_t)c]) { l.channel = c; return; }
    l.channel = std::min(1, channels - 1);   // every channel in use: it shares
}
bool Doc::importMidi(const std::string& path, ImportMode mode, std::string& err, const std::vector<ImportPick>* picks) {
    Smf smf;
    if (!readSmf(path, smf, err)) return false;
    const std::string src = baseName(path);
    for (Layer& l : smf.layers) l.source = src;

    const bool wasEmpty = root.notes.empty() && root.branches.empty();
    if (mode == ImportMode::Replace || (wasEmpty && !picks)) {
        const std::vector<tonal::Home> keepHomes = homes;
        *this = Doc();
        homes = keepHomes;
        title = src;
        layers = std::move(smf.layers);
        tempo = std::move(smf.tempo);
        meters = std::move(smf.meters);
        root.notes.reserve(smf.notes.size());
        for (const RawNote& r : smf.notes) {
            Note n; n.id = nextNote++; n.start = r.start; n.len = r.len;
            n.pitch = (uint8_t)r.key; n.vel = (uint8_t)r.vel; n.layer = (uint16_t)r.layer;
            root.notes.push_back(n);
        }
        root.sortNotes();
        if (homes.empty() && smf.hasKey) homes.push_back({ scaleFromKey(smf.keySharps, smf.keyMinor), -1.0 });
        endBeat = 16.0;
        rebuildTime();
        noteContentEnd();
        return true;
    }

    // Adding to what is here: its layers come in beside the existing ones.
    // What is here is never touched: only new channels and new notes are added.
    if (wasEmpty) { tempo = smf.tempo; meters = smf.meters; if (title.empty()) title = src; rebuildTime(); }
    const int layerCountBefore = (int)layers.size();
    std::vector<int> target(smf.layers.size());
    for (size_t i = 0; i < smf.layers.size(); ++i) {
        const ImportPick pick = picks && i < picks->size() ? (*picks)[i] : ImportPick{};
        if (pick.target == -2) { target[i] = -1; continue; }
        if (pick.target >= 0 && pick.target < (int)layers.size()) { target[i] = pick.target; continue; }
        Layer l = smf.layers[i];
        l.color = layerColor((int)layers.size());
        l.group = pick.group >= 0 ? pick.group : 0;
        l.channel = pick.channel >= 0 ? pick.channel : -1;   // -1: the caller finds it a free one
        target[i] = (int)layers.size();
        layers.push_back(l);
    }
    std::vector<Note> incoming; incoming.reserve(smf.notes.size());
    double shift = 0.0;
    if (mode == ImportMode::Append) {
        double last = 0.0;
        forEachLane([&](const Lane& l) { for (const Note& n : l.notes) last = std::max(last, n.end()); });
        const int bar = barAt(std::max(0.0, last - 1e-6));
        shift = bars().empty() ? last : bars()[(size_t)bar].start + bars()[(size_t)bar].beats;
        for (const TempoPt& t : smf.tempo) tempo.push_back({ t.beat + shift, t.bpm });
        for (const MeterPt& m : smf.meters) meters.push_back({ m.beat + shift, m.num, m.den });
    }
    for (const RawNote& r : smf.notes) {
        if (r.layer < 0 || r.layer >= (int)target.size() || target[(size_t)r.layer] < 0) continue;
        Note n; n.id = nextNote++; n.start = r.start + shift; n.len = r.len;
        n.pitch = (uint8_t)r.key; n.vel = (uint8_t)r.vel; n.layer = (uint16_t)target[(size_t)r.layer];
        incoming.push_back(n);
    }
    std::sort(incoming.begin(), incoming.end(), [](const Note& a, const Note& b) { return a.start < b.start; });

    if (incoming.empty()) { noteContentEnd(); return true; }
    // Notes merged into a channel you already have: where they overlap its notes in time
    // they become parallel versions, to settle in the merge editor. Everything else just joins.
    lastConflicts.clear();
    std::vector<char> merged(layers.size(), 0);
    for (size_t i = 0; i < target.size(); ++i) if (target[i] >= 0 && target[i] < layerCountBefore) merged[(size_t)target[i]] = 1;
    if (mode != ImportMode::Append && std::find(merged.begin(), merged.end(), (char)1) != merged.end()) {
        root.sortNotes();
        struct Span { double a, b; };
        std::vector<Span> spans;
        std::map<int, std::vector<Span>> busy;   // merged spans per channel, in order
        for (const Note& n : root.notes) if (n.layer < merged.size() && merged[n.layer]) {
            auto& v = busy[n.layer];
            if (!v.empty() && n.start <= v.back().b) v.back().b = std::max(v.back().b, n.end()); else v.push_back({ n.start, n.end() });
        }
        for (const Note& n : incoming) {
            auto it = busy.find(n.layer);
            if (it == busy.end()) continue;
            const auto& v = it->second;
            auto u = std::upper_bound(v.begin(), v.end(), n.start, [](double x, const Span& s) { return x < s.a; });
            const bool hit = (u != v.end() && u->a < n.end() - 1e-6) || (u != v.begin() && (u - 1)->b > n.start + 1e-6);
            if (hit) spans.push_back({ n.start, n.end() });
        }
        if (!spans.empty()) {
            std::sort(spans.begin(), spans.end(), [](const Span& x, const Span& y) { return x.a < y.a; });
            std::vector<Span> blocks;
            // Overlaps less than a 4/4 bar apart are one thing to decide.
            for (const Span& s : spans) { if (!blocks.empty() && s.a <= blocks.back().b + 4.0) blocks.back().b = std::max(blocks.back().b, s.b); else blocks.push_back(s); }
            // A block holds whole notes: grow it over anything of those channels it touches, until it stops growing.
            const auto inMergedChannel = [&](const Note& n) { return n.layer < merged.size() && merged[n.layer]; };
            for (bool grew = true; grew;) {
                grew = false;
                for (Span& s : blocks) {
                    const auto widen = [&](const Note& n) { if (inMergedChannel(n) && n.start < s.b - 1e-6 && n.end() > s.a + 1e-6 && (n.start < s.a - 1e-6 || n.end() > s.b + 1e-6)) { s.a = std::min(s.a, n.start); s.b = std::max(s.b, n.end()); grew = true; } };
                    for (const Note& n : root.notes) widen(n);
                    for (const Note& n : incoming) widen(n);
                }
                std::vector<Span> joined;
                for (const Span& s : blocks) { if (!joined.empty() && s.a <= joined.back().b) joined.back().b = std::max(joined.back().b, s.b); else joined.push_back(s); }
                blocks = std::move(joined);
            }
            for (const Span& s : blocks) {
                const auto takes = [&](const Note& n) { return inMergedChannel(n) && n.start >= s.a - 1e-6 && n.start < s.b - 1e-6; };
                Lane v0; v0.id = nextLane++; v0.name = "Current";
                Lane v1; v1.id = nextLane++; v1.name = src;
                for (const Note& n : root.notes) if (takes(n)) v0.notes.push_back(n);
                for (const Note& n : incoming) if (takes(n)) v1.notes.push_back(n);
                root.notes.erase(std::remove_if(root.notes.begin(), root.notes.end(), takes), root.notes.end());
                incoming.erase(std::remove_if(incoming.begin(), incoming.end(), takes), incoming.end());
                v0.sortNotes(); v1.sortNotes();
                Branch b; b.id = nextBranch++; b.start = s.a; b.end = s.b;
                b.lanes.push_back(std::move(v0)); b.lanes.push_back(std::move(v1));
                root.branches.push_back(std::move(b));
                lastConflicts.push_back(root.branches.back().id);
            }
        }
    }
    if (mode != ImportMode::Parallel) {
        root.notes.insert(root.notes.end(), incoming.begin(), incoming.end());
        root.sortNotes();
        noteContentEnd();
        return true;
    }

    // Parallel: anything that clashes in time with the main line becomes a branch,
    // what was here as one variant and the file as another. Nothing is lost.
    root.sortNotes();
    std::vector<std::pair<double, double>> busy;       // merged spans of the main line
    for (const Note& n : root.notes) {
        if (!busy.empty() && n.start <= busy.back().second) busy.back().second = std::max(busy.back().second, n.end());
        else busy.push_back({ n.start, n.end() });
    }
    const auto clashes = [&](double a, double b) {
        auto it = std::upper_bound(busy.begin(), busy.end(), a, [](double v, const std::pair<double, double>& s) { return v < s.first; });
        if (it != busy.begin() && (it - 1)->second > a) return true;
        return it != busy.end() && it->first < b;
    };
    std::vector<Note> clash;
    for (const Note& n : incoming) {
        if (clashes(n.start, n.end())) clash.push_back(n);
        else root.notes.push_back(n);
    }
    if (!clash.empty()) {
        double lo = clash.front().start, hi = clash.front().end();
        for (const Note& n : clash) { lo = std::min(lo, n.start); hi = std::max(hi, n.end()); }
        std::vector<Note> existing;
        root.notes.erase(std::remove_if(root.notes.begin(), root.notes.end(), [&](const Note& n) {
            const bool inSpan = n.start < hi && lo < n.end();
            if (inSpan) { existing.push_back(n); lo = std::min(lo, n.start); hi = std::max(hi, n.end()); }
            return inSpan;
        }), root.notes.end());
        Branch b; b.id = nextBranch++; b.start = lo; b.end = hi;
        Lane v0; v0.id = nextLane++; v0.name = title.empty() ? "Before" : title; v0.notes = std::move(existing); v0.sortNotes();
        Lane v1; v1.id = nextLane++; v1.name = src; v1.notes = std::move(clash); v1.sortNotes();
        b.lanes.push_back(std::move(v0));
        b.lanes.push_back(std::move(v1));
        root.branches.push_back(std::move(b));
    }
    root.sortNotes();
    noteContentEnd();
    return true;
}

// ── Standard MIDI file: write ────────────────────────────────────────────────
namespace {
void putVlq(std::vector<uint8_t>& o, uint64_t v) {
    uint8_t tmp[10]; int n = 0;
    tmp[n++] = (uint8_t)(v & 0x7F);
    while ((v >>= 7) != 0) tmp[n++] = (uint8_t)((v & 0x7F) | 0x80);
    while (n > 0) o.push_back(tmp[--n]);
}
void putChunk(std::ofstream& f, const char* id, const std::vector<uint8_t>& b) {
    f.write(id, 4);
    const uint32_t n = (uint32_t)b.size();
    const uint8_t len[4] = { (uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n };
    f.write((const char*)len, 4);
    f.write((const char*)b.data(), (std::streamsize)b.size());
}
} // namespace

bool Doc::exportMidi(const std::string& path, std::string& err, double fromBeat, double toBeat) const {
    constexpr int tpq = 480;
    std::ofstream f(P(path), std::ios::binary);
    if (!f) { err = "Could not write the file."; return false; }
    std::vector<const Note*> notes;
    collectPlayed(notes, true);
    const bool ranged = fromBeat >= 0.0 && toBeat > fromBeat;
    const double beat0 = ranged ? fromBeat : 0.0;
    if (ranged) notes.erase(std::remove_if(notes.begin(), notes.end(), [&](const Note* n) { return n->start < fromBeat - 1e-6 || n->start >= toBeat; }), notes.end());

    // A MIDI channel holds one instrument. Channels that would collide move to a free one,
    // or the second program change would turn the first instrument into the second.
    std::vector<int> chanOf(layers.size(), 0);
    {
        std::vector<char> used(layers.size(), 0);
        for (const Note* n : notes) if (n->layer < layers.size()) used[n->layer] = 1;
        int programOn[16]; for (int& p : programOn) p = -1;
        for (size_t i = 0; i < layers.size(); ++i) {
            if (!used[i]) continue;
            const Layer& l = layers[i];
            if (l.drum) { chanOf[i] = 9; continue; }
            int c = l.midiChannel & 15;
            if (c == 9 || (programOn[c] >= 0 && programOn[c] != l.program)) {
                int found = -1;
                for (int k = 0; k < 16 && found < 0; ++k) if (k != 9 && (programOn[k] < 0 || programOn[k] == l.program)) found = k;
                c = found >= 0 ? found : (c == 9 ? 0 : c);   // more than 15 instruments: a .mid can't hold them
            }
            programOn[c] = l.program;
            chanOf[i] = c;
        }
    }
    struct Ev { uint64_t tick; int order; uint8_t a, b, c; };
    std::vector<std::vector<Ev>> perLayer(layers.size());
    for (const Note* n : notes) {
        if (n->layer >= layers.size()) continue;
        const int ch = chanOf[n->layer];
        const uint64_t t0 = (uint64_t)std::llround((n->start - beat0) * tpq), t1 = std::max(t0 + 1, (uint64_t)std::llround(((ranged ? std::min(n->end(), toBeat) : n->end()) - beat0) * tpq));
        perLayer[n->layer].push_back({ t0, 1, (uint8_t)(0x90 | ch), n->pitch, (uint8_t)std::max(1, n->playVel()) });
        perLayer[n->layer].push_back({ t1, 0, (uint8_t)(0x80 | ch), n->pitch, 0 });
    }

    int trackCount = 1;
    for (const auto& t : perLayer) if (!t.empty()) ++trackCount;
    const uint8_t header[6] = { 0, 1, (uint8_t)(trackCount >> 8), (uint8_t)trackCount, (uint8_t)(tpq >> 8), (uint8_t)tpq };
    f.write("MThd", 4);
    const uint8_t six[4] = { 0, 0, 0, 6 };
    f.write((const char*)six, 4);
    f.write((const char*)header, 6);

    // Track 0: tempo and meter.
    {
        struct Meta { uint64_t tick; std::vector<uint8_t> data; };
        std::vector<Meta> metas;
        for (const TempoPt& t : tempo) {
            const int us = (int)std::lround(60000000.0 / std::max(1.0, t.bpm));
            metas.push_back({ (uint64_t)std::llround(std::max(0.0, t.beat - beat0) * tpq), { 0xFF, 0x51, 3, (uint8_t)(us >> 16), (uint8_t)(us >> 8), (uint8_t)us } });
        }
        for (const MeterPt& m : meters) {
            int pow2 = 0; while ((1 << pow2) < m.den && pow2 < 6) ++pow2;
            metas.push_back({ (uint64_t)std::llround(std::max(0.0, m.beat - beat0) * tpq), { 0xFF, 0x58, 4, (uint8_t)m.num, (uint8_t)pow2, 24, 8 } });
        }
        std::stable_sort(metas.begin(), metas.end(), [](const Meta& a, const Meta& b) { return a.tick < b.tick; });
        std::vector<uint8_t> tr;
        uint64_t last = 0;
        for (const Meta& m : metas) { putVlq(tr, m.tick - last); last = m.tick; tr.insert(tr.end(), m.data.begin(), m.data.end()); }
        putVlq(tr, 0); tr.push_back(0xFF); tr.push_back(0x2F); tr.push_back(0);
        putChunk(f, "MTrk", tr);
    }
    for (size_t li = 0; li < perLayer.size(); ++li) {
        auto& evs = perLayer[li];
        if (evs.empty()) continue;
        std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.tick != b.tick ? a.tick < b.tick : a.order < b.order; });
        std::vector<uint8_t> tr;
        const Layer& l = layers[li];
        putVlq(tr, 0);
        tr.push_back(0xFF); tr.push_back(0x03); putVlq(tr, l.name.size());
        tr.insert(tr.end(), l.name.begin(), l.name.end());
        putVlq(tr, 0); tr.push_back((uint8_t)(0xC0 | chanOf[li])); tr.push_back((uint8_t)(l.program & 0x7F));
        uint64_t last = 0;
        for (const Ev& e : evs) {
            putVlq(tr, e.tick - last); last = e.tick;
            tr.push_back(e.a); tr.push_back(e.b); tr.push_back(e.c);
        }
        putVlq(tr, 0); tr.push_back(0xFF); tr.push_back(0x2F); tr.push_back(0);
        putChunk(f, "MTrk", tr);
    }
    if (!f.good()) { err = "Could not write the file."; return false; }
    return true;
}

// ── Project ──────────────────────────────────────────────────────────────────
namespace {
json laneToJson(const Lane& l) {
    json j;
    j["id"] = l.id; j["name"] = l.name;
    std::vector<double> flat; flat.reserve(l.notes.size() * 5);
    for (const Note& n : l.notes) { flat.push_back(n.start); flat.push_back(n.len); flat.push_back(n.pitch); flat.push_back(n.vel); flat.push_back(n.layer); }
    j["notes"] = std::move(flat);
    json amps = json::array();
    for (size_t i = 0; i < l.notes.size(); ++i) if (l.notes[i].amp != 1.0f) { amps.push_back(i); amps.push_back(l.notes[i].amp); }
    if (!amps.empty()) j["amps"] = std::move(amps);
    json bs = json::array();
    for (const Branch& b : l.branches) {
        json jb;
        jb["id"] = b.id; jb["start"] = b.start; jb["end"] = b.end; jb["export"] = b.exportLane; jb["listen"] = b.listenLane;
        json ls = json::array();
        for (const Lane& c : b.lanes) ls.push_back(laneToJson(c));
        jb["lanes"] = std::move(ls);
        bs.push_back(std::move(jb));
    }
    j["branches"] = std::move(bs);
    return j;
}
void laneFromJson(const json& j, Lane& l, int& nextNote) {
    l.id = j.value("id", 1);
    l.name = j.value("name", std::string());
    const auto& flat = j.at("notes");
    l.notes.clear(); l.notes.reserve(flat.size() / 5);
    for (size_t i = 0; i + 4 < flat.size(); i += 5) {
        Note n; n.id = nextNote++;
        n.start = flat[i].get<double>(); n.len = flat[i + 1].get<double>();
        n.pitch = (uint8_t)flat[i + 2].get<int>(); n.vel = (uint8_t)flat[i + 3].get<int>(); n.layer = (uint16_t)flat[i + 4].get<int>();
        l.notes.push_back(n);
    }
    if (j.contains("amps")) {   // saved by index, so before anything reorders them
        const auto& am = j["amps"];
        for (size_t i = 0; i + 1 < am.size(); i += 2) { const size_t k = am[i].get<size_t>(); if (k < l.notes.size()) l.notes[k].amp = am[i + 1].get<float>(); }
    }
    l.sortNotes();
    l.branches.clear();
    for (const auto& jb : j.at("branches")) {
        Branch b;
        b.id = jb.value("id", 0); b.start = jb.value("start", 0.0); b.end = jb.value("end", 0.0);
        b.exportLane = jb.value("export", 0); b.listenLane = jb.value("listen", -1);
        for (const auto& jl : jb.at("lanes")) { Lane c; laneFromJson(jl, c, nextNote); b.lanes.push_back(std::move(c)); }
        l.branches.push_back(std::move(b));
    }
}
} // namespace

bool Doc::saveProject(const std::string& pathOut, std::string& err) const {
    json r;
    r["format"] = 3;
    {
        json jv; jv["folded"] = view.folded; jv["grid"] = view.grid; jv["position"] = view.position; jv["snapScale"] = view.snapScale;
        jv["askBeforePlay"] = view.askBeforePlay; jv["linkScroll"] = view.linkScroll; jv["active"] = view.active; jv["filterOn"] = view.filterOn; jv["filterA"] = view.filterA; jv["filterB"] = view.filterB;
        r["view"] = std::move(jv);
    }
    r["title"] = title; r["endBeat"] = endBeat;
    r["nextLane"] = nextLane; r["nextBranch"] = nextBranch;
    r["root"] = laneToJson(root);
    json ls = json::array();
    for (const Layer& l : layers)
        ls.push_back({ {"name", l.name}, {"source", l.source}, {"program", l.program}, {"drum", l.drum}, {"midi", l.midiChannel}, {"color", l.color},
                       {"group", l.group}, {"channel", l.channel}, {"editing", l.editing}, {"hidden", l.hidden}, {"paperFrom", l.paperFrom}, {"mute", l.mute}, {"solo", l.solo},
                       {"gain", l.gain}, {"octave", l.baseOctave} });
    r["layers"] = std::move(ls);
    json ts = json::array(); for (const TempoPt& t : tempo) ts.push_back({ t.beat, t.bpm });
    r["tempo"] = std::move(ts);
    json ms = json::array(); for (const MeterPt& m : meters) ms.push_back({ m.beat, m.num, m.den });
    r["meters"] = std::move(ms);
    json hs = json::array(); for (const tonal::Home& h : homes) hs.push_back({ h.scale.root, h.scale.type, h.feeling });
    r["homes"] = std::move(hs);
    r["params"] = { params.s, params.lambda, params.tau };
    r["paper"] = { {"bpmEveryBar", paper.bpmEveryBar}, {"breakAtChange", paper.breakAtChange}, {"accents", paper.accents} };
    json bp = json::array();
    for (const auto& kv : barProps) {
        json sc = json::array(); for (const tonal::Scale& s : kv.second.scales) sc.push_back({ s.root, s.type });
        bp.push_back({ {"bar", kv.first}, {"grid", kv.second.grid}, {"scales", std::move(sc)}, {"write", kv.second.writeLayer}, {"pbpm", kv.second.paperBpm} });
    }
    r["bars"] = std::move(bp);
    // Write to the side, then swap: a crash mid-write never eats the last good save.
    const std::string tmp = pathOut + ".tmp";
    {
        std::ofstream f(P(tmp), std::ios::binary);
        if (!f) { err = "Could not write the project."; return false; }
        f << r.dump(-1, ' ', false, json::error_handler_t::replace);
        if (!f.good()) { err = "Could not write the project."; return false; }
    }
    std::error_code ec;
    // The last good save stays beside the new one.
    if (pathOut.find("autosave") == std::string::npos && fs::exists(P(pathOut), ec)) fs::copy_file(P(pathOut), P(pathOut + ".bak"), fs::copy_options::overwrite_existing, ec);
    ec.clear();
    fs::rename(P(tmp), P(pathOut), ec);
    if (ec) { err = "Could not write the project."; return false; }
    return true;
}

bool Doc::loadProject(const std::string& pathIn, std::string& err) {
    std::ifstream f(P(pathIn), std::ios::binary);
    if (!f) { err = "Could not open the project."; return false; }
    json r;
    try { f >> r; } catch (const std::exception&) { err = "That project file is damaged."; return false; }
    Doc d;
    d.path = pathIn;
    try {
        if (r.value("format", 1) > 3) { err = "This project was saved by a newer version."; return false; }
        if (r.value("format", 1) >= 2) {
            if (r.contains("view")) {
                const json& jv = r["view"];
                d.view.folded = jv.value("folded", std::vector<int>()); d.view.grid = jv.value("grid", 0.0); d.view.position = jv.value("position", 0.0);
                d.view.snapScale = jv.value("snapScale", false); d.view.askBeforePlay = jv.value("askBeforePlay", true); d.view.linkScroll = jv.value("linkScroll", true); d.view.active = jv.value("active", 0); d.view.filterOn = jv.value("filterOn", false); d.view.filterA = jv.value("filterA", 0.0); d.view.filterB = jv.value("filterB", 0.0);
            }
            d.title = r.value("title", std::string());
            if (r.contains("paper")) { const json& p = r["paper"]; d.paper.bpmEveryBar = p.value("bpmEveryBar", false); d.paper.breakAtChange = p.value("breakAtChange", false); d.paper.accents = p.value("accents", false); }
            d.endBeat = r.value("endBeat", 64.0);
            d.nextLane = r.value("nextLane", 2);
            d.nextBranch = r.value("nextBranch", 1);
            laneFromJson(r.at("root"), d.root, d.nextNote);
            for (const auto& j : r.at("layers")) {
                Layer l;
                l.name = j.value("name", std::string()); l.source = j.value("source", std::string());
                l.program = j.value("program", 0); l.drum = j.value("drum", false); l.midiChannel = j.value("midi", 0);
                l.color = j.value("color", 0xFFFFFFFFu); l.group = j.value("group", 0); l.channel = j.value("channel", 0);
                l.editing = j.value("editing", true); l.hidden = j.value("hidden", false); l.paperFrom = j.value("paperFrom", 0);
                l.mute = j.value("mute", false); l.solo = j.value("solo", false);
                l.gain = j.value("gain", 1.0f); l.baseOctave = j.value("octave", 4);
                d.layers.push_back(std::move(l));
            }
            d.tempo.clear(); for (const auto& j : r.at("tempo")) d.tempo.push_back({ j[0].get<double>(), j[1].get<double>() });
            d.meters.clear(); for (const auto& j : r.at("meters")) d.meters.push_back({ j[0].get<double>(), j[1].get<int>(), j[2].get<int>() });
            for (const auto& j : r.at("homes")) d.homes.push_back({ tonal::Scale{ j[0].get<int>(), j[1].get<int>() }, j[2].get<double>() });
            const auto& p = r.at("params"); d.params.s = p[0]; d.params.lambda = p[1]; d.params.tau = p[2];
            for (const auto& j : r.at("bars")) {
                BarProps bp; bp.grid = j.value("grid", 0); bp.writeLayer = j.value("write", -1); bp.paperBpm = j.value("pbpm", 0.0);
                for (const auto& s : j.at("scales")) bp.scales.push_back(tonal::Scale{ s[0].get<int>(), s[1].get<int>() });
                d.barProps[j.at("bar").get<int>()] = std::move(bp);
            }
        } else {
            // The classic editor's project: 16 channels, one level of branches.
            d.endBeat = r.value("timelineLengthBeats", 64.0);
            std::map<int, int> layerOfChannel;
            const auto layerFor = [&](int ch, const std::string& src) {
                auto it = layerOfChannel.find(ch);
                if (it != layerOfChannel.end()) return it->second;
                const int li = d.addLayer("Channel " + std::to_string(ch + 1), 0, ch == 9, src);
                d.layers[(size_t)li].midiChannel = ch & 15;
                layerOfChannel[ch] = li;
                return li;
            };
            const auto readNotes = [&](const json& arr, Lane& l) {
                for (const auto& j : arr) {
                    Note n; n.id = d.nextNote++;
                    n.pitch = (uint8_t)std::clamp(j.value("pitch", 60), 0, 127);
                    n.start = j.value("start", 0.0); n.len = j.value("length", 1.0);
                    n.layer = (uint16_t)layerFor(j.value("channel", 0), j.value("source", std::string()));
                    l.notes.push_back(n);
                }
                l.sortNotes();
            };
            readNotes(r.value("notes", json::array()), d.root);
            for (const auto& jb : r.value("branches", json::array())) {
                Branch b; b.id = d.nextBranch++;
                b.start = jb.value("startBeat", 0.0); b.end = jb.value("endBeat", 0.0);
                b.exportLane = jb.value("keepVersionForExport", 0); b.listenLane = jb.value("auditionVersion", -1);
                int v = 0;
                for (const auto& jv : jb.value("versions", json::array())) {
                    Lane l; l.id = d.nextLane++; l.name = std::string(1, (char)('A' + v++ % 26));
                    readNotes(jv, l);
                    b.lanes.push_back(std::move(l));
                }
                if (b.lanes.size() >= 1) d.root.branches.push_back(std::move(b));
            }
        }
    } catch (const std::exception&) { err = "That project file is damaged."; return false; }
    d.nextNote = std::max(d.nextNote, 1);
    d.rebuildTime();
    d.noteContentEnd();
    *this = std::move(d);
    return true;
}

bool Doc::saveLegacyProject(const std::string& pathOut) const {
    const auto noteJ = [&](const Note& n) {
        const int ch = n.layer < layers.size() ? layers[n.layer].midiChannel & 15 : 0;
        return json{ {"pitch", n.pitch}, {"channel", ch}, {"start", n.start}, {"length", n.len}, {"source", n.layer < layers.size() ? layers[n.layer].source : std::string()} };
    };
    // Variants inside variants flatten to the chosen one: the classic editor has one level.
    std::function<void(const Lane&, json&)> flatten = [&](const Lane& l, json& out) {
        for (const Note& n : l.notes) out.push_back(noteJ(n));
        for (const Branch& b : l.branches) {
            const int v = b.playedLane();
            if (v >= 0 && v < (int)b.lanes.size()) flatten(b.lanes[(size_t)v], out);
        }
    };
    json r;
    r["timelineLengthBeats"] = endBeat;
    json notes = json::array();
    for (const Note& n : root.notes) notes.push_back(noteJ(n));
    r["notes"] = std::move(notes);
    json bs = json::array();
    for (const Branch& b : root.branches) {
        json jb; jb["startBeat"] = b.start; jb["endBeat"] = b.end; jb["keepVersionForExport"] = b.exportLane; jb["auditionVersion"] = b.listenLane;
        json vs = json::array();
        for (const Lane& l : b.lanes) { json v = json::array(); flatten(l, v); vs.push_back(std::move(v)); }
        jb["versions"] = std::move(vs);
        bs.push_back(std::move(jb));
    }
    r["branches"] = std::move(bs);
    std::ofstream f(P(pathOut));
    if (!f) return false;
    f << r.dump(-1, ' ', false, json::error_handler_t::replace);
    return f.good();
}

// ── Chords ───────────────────────────────────────────────────────────────────
const std::vector<ChordShape>& chordShapes() {
    static const std::vector<ChordShape> s = {
        {"Fifth (power chord)", {0, 7}},
        {"Major triad", {0, 4, 7}},
        {"Minor triad", {0, 3, 7}},
        {"Augmented", {0, 4, 8}},
        {"Diminished", {0, 3, 6}},
        {"Sus 2", {0, 2, 7}},
        {"Sus 4", {0, 5, 7}},
        {"Major 6th", {0, 4, 7, 9}},
        {"Minor 6th", {0, 3, 7, 9}},
        {"Major 7th", {0, 4, 7, 11}},
        {"Minor 7th", {0, 3, 7, 10}},
        {"Dominant 7th", {0, 4, 7, 10}},
        {"Half-diminished 7th", {0, 3, 6, 10}},
        {"Diminished 7th", {0, 3, 6, 9}},
        {"Add 9", {0, 4, 7, 14}},
        {"Minor add 9", {0, 3, 7, 14}},
        {"Dominant 9th", {0, 4, 7, 10, 14}},
        {"Major 9th", {0, 4, 7, 11, 14}},
        {"Minor 9th", {0, 3, 7, 10, 14}},
        {"Dominant 11th", {0, 4, 7, 10, 14, 17}},
        {"Dominant 13th", {0, 4, 7, 10, 14, 17, 21}},
    };
    return s;
}
ChordName nameChord(tonal::Mask pcs, int bassPc) {
    static std::vector<std::vector<ChordName>> table;   // all names of each mask
    if (table.empty()) {
        table.resize(4096);
        for (int root = 0; root < 12; ++root)
            for (int i = 0; i < (int)chordShapes().size(); ++i) {
                int m = 0;
                for (int off : chordShapes()[(size_t)i].offsets) m |= 1 << ((root + off) % 12);
                table[(size_t)m].push_back({ root, i });
            }
    }
    const auto& all = table[pcs & 0xFFF];
    if (all.empty()) return {};
    for (const ChordName& c : all) if (c.root == bassPc) return c;   // the bass decides between inversions
    return all.front();
}
std::string chordText(tonal::Mask pcs, int bassPc) {
    const ChordName c = nameChord(pcs, bassPc);
    if (c.root < 0) return "";
    return std::string(tonal::pcName(c.root)) + " " + chordShapes()[(size_t)c.shape].label;
}
void chordRegions(const Lane& lane, const std::vector<Layer>& layers, std::vector<ChordRegion>& out) {
    out.clear();
    struct Ev { double t; int pitch; int dir; };
    std::vector<Ev> evs; evs.reserve(lane.notes.size() * 2);
    for (const Note& n : lane.notes) {
        if (n.layer >= layers.size() || layers[n.layer].drum || layers[n.layer].hidden || !layers[n.layer].editing) continue;
        if (n.len < 0.5) continue;   // runs and passing notes don't make a chord
        evs.push_back({ n.start, n.pitch, 1 });
        evs.push_back({ n.end(), n.pitch, -1 });
    }
    std::sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.t < b.t; });
    int count[128] = {}, pcCount[12] = {};
    size_t i = 0;
    double prevT = evs.empty() ? 0.0 : evs.front().t;
    tonal::Mask mask = 0; int bass = -1;
    const auto emit = [&](double a, double b) {
        if (b - a < 1.0 / 32.0 || tonal::countBits(mask) < 3) return;   // three notes at least
        const ChordName c = nameChord(mask, bass);
        if (c.root < 0) return;
        if (!out.empty() && out.back().pcs == mask && a - out.back().end < 0.25) { out.back().end = b; return; }   // a tiny gap between note-offs is still the same chord
        out.push_back({ a, b, mask, bass });
    };
    while (i < evs.size()) {
        const double t = evs[i].t;
        emit(prevT, t);
        while (i < evs.size() && evs[i].t == t) {
            const Ev& e = evs[i++];
            count[e.pitch] += e.dir;
            pcCount[e.pitch % 12] += e.dir;
        }
        mask = 0; bass = -1;
        for (int p = 0; p < 12; ++p) if (pcCount[p] > 0) mask |= (tonal::Mask)(1u << p);
        for (int p = 0; p < 128; ++p) if (count[p] > 0) { bass = p % 12; break; }
        prevT = t;
    }
    // Only what stays a beat or more is worth naming.
    out.erase(std::remove_if(out.begin(), out.end(), [](const ChordRegion& r) { return r.end - r.start < 1.0 - 1e-6; }), out.end());
}

// ── Analysis ─────────────────────────────────────────────────────────────────
double Doc::paperBpmAt(int bar) const {
    auto it = barProps.upper_bound(bar);
    while (it != barProps.begin()) { --it; if (it->second.paperBpm > 0.0) return it->second.paperBpm; }
    return 0.0;
}
int Doc::fitGrid(int bar) const {
    if (bar < 0 || bar >= (int)m_bars.size()) return 0;
    const Bar& b = m_bars[(size_t)bar];
    std::vector<const Note*> notes; collectPlayed(notes);
    std::vector<double> at;
    for (const Note* n : notes) if (n->start >= b.start - 1e-6 && n->start < b.start + b.beats - 1e-6 && n->layer < layers.size() && !layers[n->layer].drum) at.push_back(n->start - b.start);
    for (int g : { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 15, 16, 18, 20, 24, 28, 32, 36, 48 }) {
        const double step = b.beats / g;
        bool fits = true;
        for (double a : at) if (std::fabs(a - std::round(a / step) * step) > 0.02) { fits = false; break; }
        if (fits) return g;
    }
    return 0;
}
int Doc::writeLayerAt(double beat) const {
    auto it = barProps.upper_bound(barAt(beat));
    while (it != barProps.begin()) {
        --it;
        const int w = it->second.writeLayer;
        if (w >= 0 && w < (int)layers.size()) return w;
    }
    for (int i = 0; i < (int)layers.size(); ++i) if (!layers[(size_t)i].drum) return i;
    return -1;
}

std::vector<Frame> analyze(const Doc& doc, bool onlyEditing, int focus) {
    std::vector<Frame> frames;
    if (doc.homes.empty()) return frames;
    const tonal::Homes h(doc.homes, doc.params);
    std::vector<const Note*> notes;
    doc.collectPlayed(notes);
    struct Edge { double at; int pitch; };
    std::vector<Edge> starts, ends;
    std::vector<double> cuts;
    for (const Note* n : notes) {
        if (n->layer >= doc.layers.size() || doc.layers[n->layer].drum) continue;
        if (onlyEditing && !doc.layers[n->layer].editing) continue;
        if (focus >= 0 && (int)n->layer != focus) continue;
        if (focus == -2 && (int)n->layer != doc.writeLayerAt(n->start)) continue;
        starts.push_back({ n->start, n->pitch }); ends.push_back({ n->end(), n->pitch });
        cuts.push_back(n->start); cuts.push_back(n->end());
    }
    if (starts.empty()) return frames;
    const auto byTime = [](const Edge& a, const Edge& b) { return a.at < b.at; };
    std::sort(starts.begin(), starts.end(), byTime);
    std::sort(ends.begin(), ends.end(), byTime);
    std::sort(cuts.begin(), cuts.end());
    // Moments closer than 1/14 beat are one moment.
    std::vector<double> times;
    for (double c : cuts) if (times.empty() || c - times.back() >= 1.0 / 14.0) times.push_back(c);
    if (cuts.back() > times.back()) times.back() = cuts.back();

    // Each mask is described once: a song repeats its chords.
    std::vector<int> cacheIndex(4096, -1);
    std::vector<tonal::Emotion> cache;
    std::vector<double> b;
    int count[128] = {}, pc[12] = {};
    size_t si = 0, ei = 0;
    for (size_t i = 0; i + 1 < times.size(); ++i) {
        const double a = times[i], z = times[i + 1], mid = (a + z) * 0.5;
        while (si < starts.size() && starts[si].at <= mid) { ++count[starts[si].pitch]; ++pc[starts[si].pitch % 12]; ++si; }
        while (ei < ends.size() && ends[ei].at <= mid) { --count[ends[ei].pitch]; --pc[ends[ei].pitch % 12]; ++ei; }
        tonal::Mask mask = 0; int bass = -1;
        for (int p = 0; p < 12; ++p) if (pc[p] > 0) mask |= (tonal::Mask)(1u << p);
        for (int p = 0; p < 128; ++p) if (count[p] > 0) { bass = p % 12; break; }
        const double sec = doc.beatToSec(a), dt = doc.beatToSec(z) - sec;
        // The same notes still sounding are the same chord: an exact integral allows joining.
        if (!frames.empty() && frames.back().pcs == mask) {
            Frame& f = frames.back();
            f.dt += dt;
            if (mask != 0) {
                const double keep = std::exp(-dt / h.par.tau);
                f.Mf = 0;
                for (size_t k = 0; k < b.size(); ++k) { b[k] = f.P[k] + (b[k] - f.P[k]) * keep; f.Mf += b[k] * h.homes[k].feeling; }
                f.b = b;
                f.speed = f.dt > 0 ? std::fabs(f.Mf - [&] { double o = 0; for (size_t k = 0; k < b.size(); ++k) o += f.b0[k] * h.homes[k].feeling; return o; }()) / f.dt : 0.0;
            }
            continue;
        }
        Frame f; f.beat = a; f.sec = sec; f.dt = dt; f.pcs = mask; f.bass = bass;
        if (mask != 0) {
            if (cacheIndex[mask] < 0) { cacheIndex[mask] = (int)cache.size(); cache.push_back(h.describe(mask)); }
            const tonal::Emotion& e = cache[(size_t)cacheIndex[mask]];
            f.T = e.T; f.P = e.P; f.H = e.H; f.M = e.M; f.U = e.U;
            if (b.empty()) b = e.P;
            f.b0 = b;
            double old = 0;
            for (size_t k = 0; k < b.size(); ++k) { f.S += 0.5 * std::fabs(e.P[k] - b[k]); old += b[k] * h.homes[k].feeling; }
            const double keep = std::exp(-dt / h.par.tau);
            for (size_t k = 0; k < b.size(); ++k) { b[k] = e.P[k] + (b[k] - e.P[k]) * keep; f.Mf += b[k] * h.homes[k].feeling; }
            f.speed = dt > 0 ? std::fabs(f.Mf - old) / dt : 0.0;
            f.b = b;
        } else if (!b.empty()) {
            // Silence: nothing new to believe, the ear's belief just stays.
            f.b = f.b0 = b;
            for (size_t k = 0; k < b.size(); ++k) f.Mf += b[k] * h.homes[k].feeling;
        }
        frames.push_back(std::move(f));
    }
    return frames;
}

void Doc::rescaleBars(int firstBar, int lastBar, const tonal::Scale& from, const tonal::Scale& to) {
    if (from == to || firstBar < 0 || firstBar >= (int)m_bars.size()) return;
    const double a = m_bars[(size_t)firstBar].start;
    const double z = lastBar + 1 < (int)m_bars.size() ? m_bars[(size_t)lastBar + 1].start : 1e18;
    forEachLane([&](Lane& l) {
        for (Note& n : l.notes)
            if (n.start >= a - 1e-6 && n.start < z - 1e-6 && n.layer < layers.size() && !layers[n.layer].drum)
                n.pitch = (uint8_t)std::clamp(tonal::moveToScale(n.pitch, from, to), 0, 127);
    });
}

} // namespace med
