// CoreTest.cpp -- midied_test.exe: checks the song core and the Two Homes maths with
// no graphics and no audio. Same worked values as twohomes.py's self-test.
//   midied_test [some.mid ...]    every file: load time, round trip, analysis time
#include "Doc.h"
#include <set>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <chrono>
#include <cstdio>
#include <cmath>

using namespace med;
static int failures = 0;
static void check(bool ok, const char* what) { if (!ok) { ++failures; std::printf("FAIL  %s\n", what); } }
static bool near(double a, double b, double tol = 0.006) { return std::fabs(a - b) <= tol; }
static tonal::Mask pcs(std::initializer_list<int> v) { tonal::Mask m = 0; for (int p : v) m |= (tonal::Mask)(1u << (p % 12)); return m; }
static double ms(std::chrono::steady_clock::time_point a) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count(); }

static void testTonal() {
    using namespace tonal;
    const Scale gsHm{ 8, HM }, bMaj{ 11, Maj };
    const Tension scaleT(makeProfile(gsHm, false));
    check(near(scaleT(pcs({ 8 })), 0.0), "T single G#");
    check(near(scaleT(pcs({ 3 })), .26), "T single D#");
    check(near(scaleT(pcs({ 11 })), .47), "T single B");
    check(near(scaleT(pcs({ 10 })), .65), "T single A#");
    check(near(scaleT(pcs({ 9 })), .81), "T single A");

    const Homes H({ { gsHm, -1.0 }, { bMaj, 1.0 } });
    struct Row { Mask c; double TG, TB, PG, M, U; const char* name; };
    const Row rows[] = {
        { pcs({ 8, 11, 3 }), 0, .67, .99, -.98, .10, "G# B D#" },
        { pcs({ 11, 3, 6 }), .80, 0, .00, .99, .05, "B D# F#" },
        { pcs({ 3, 7, 10 }), 1.03, 1.14, .66, -.33, 1.99, "D# Fx A#" },
        { pcs({ 3, 6, 10 }), 1.03, .80, .18, .65, 1.51, "D# F# A#" },
        { pcs({ 4, 8, 11, 2 }), .44, .65, .81, -.61, 1.19, "E G# B Cx" },
        { pcs({ 4, 10, 2, 7 }), 1, 1, .5, 0, 2, "E A# Cx Fx" },
        { pcs({ 9, 1, 4 }), 1.32, 1.32, .5, 0, 2.32, "A C# E" },
    };
    for (const Row& r : rows) {
        const Emotion e = H.describe(r.c);
        check(near(e.T[0], r.TG) && near(e.T[1], r.TB) && near(e.P[0], r.PG) && near(e.M, r.M) && near(e.U, r.U), r.name);
    }
    const auto felt = listen(H, { pcs({ 8, 11, 3 }), pcs({ 11, 3, 6 }) }, { 1.0, 1.0 });
    check(near(felt[1].S, .98) && near(felt[1].Mf, .50), "ear memory");

    check(romanOf(pcs({ 8, 11, 3 }), gsHm) == "i", "roman i");
    check(romanOf(pcs({ 11, 3, 6 }), bMaj) == "I", "roman I");
    check(romanOf(pcs({ 3, 7, 10 }), gsHm) == "V", "roman V");
    check(romanOf(pcs({ 3, 6, 10 }), gsHm) == "v(b7)", "roman v(b7)");
    check(romanOf(pcs({ 3, 7, 10 }), bMaj) == "III(#5)", "roman III(#5)");
    check(degreeLabel(6, gsHm) == "b7", "degree b7");
    const ClockRings rings = clockRings(gsHm);
    check(near(rings.a, 0.0, .5) && near(rings.c, .95, .02) && near(rings.b, .44, .02), "clock rings");
}

static void testDoc() {
    Doc d;
    const int a = d.addLayer("Piano", 0, false), b = d.addLayer("Bass", 33, false);
    Note& n1 = d.addNote(d.root, 60, a, 0.0, 1.0); n1.sel = true;
    d.addNote(d.root, 64, a, 0.0, 1.0).sel = true;
    d.addNote(d.root, 40, b, 4.0, 2.0);
    check(d.noteCount() == 3, "add notes");

    // Nesting: a branch, then a branch inside one of its variants.
    const int b1 = d.makeParallel(d.root);
    check(b1 > 0 && d.root.notes.size() == 1 && d.findBranch(b1)->lanes.size() == 2, "make parallel");
    Lane& va = d.findBranch(b1)->lanes[0];
    for (Note& n : va.notes) n.sel = true;
    const int b2 = d.makeParallel(va);
    check(b2 > 0 && d.parentOfBranch(b2)->id == d.findBranch(b1)->lanes[0].id, "nested parallel");
    d.findBranch(b2)->lanes[1].notes.push_back(Note{ 0.0, 1.0, d.nextNote++, (uint16_t)a, 72, 90 });
    d.findBranch(b2)->exportLane = 1;
    std::vector<const Note*> played;
    d.collectPlayed(played, true);
    check(played.size() == 2, "export follows the chosen nested variant");

    // Project round trip keeps every variant.
    std::string err;
    const char* proj = "midied_test.lmid";
    check(d.saveProject(proj, err), "save project");
    Doc e;
    check(e.loadProject(proj, err), "load project");
    check(e.noteCount() == d.noteCount() && e.findBranch(b2) && e.findBranch(b2)->exportLane == 1 && e.layers.size() == 2, "project keeps the tree");
    std::remove(proj);

    // Tempo map.
    Doc t; t.tempo = { {0.0, 120.0}, {4.0, 60.0} }; t.rebuildTime();
    check(near(t.beatToSec(4.0), 2.0) && near(t.beatToSec(6.0), 4.0) && near(t.secToBeat(4.0), 6.0), "tempo map");
    t.meters = { {0.0, 3, 4} }; t.rebuildTime();
    check(near(t.bars()[1].start, 3.0) && t.barAt(3.5) == 1, "bars");

    // Chord names, including 9ths the old table could never match.
    check(chordText(pcs({ 0, 4, 7 })) == "C Major triad", "C major");
    check(chordText(pcs({ 0, 3, 7, 10 }), 0) == "C Minor 7th", "C minor 7");
    check(chordText(pcs({ 0, 2, 4, 7, 10 }), 0) == "C Dominant 9th", "C 9th");
    Lane l; l.notes.push_back(Note{ 0.0, 2.0, 1, 0, 60, 90 }); l.notes.push_back(Note{ 0.0, 2.0, 2, 0, 64, 90 }); l.notes.push_back(Note{ 1.0, 1.0, 3, 0, 67, 90 });
    std::vector<ChordRegion> regions; std::vector<Layer> ls(1);
    chordRegions(l, ls, regions);
    check(regions.size() == 1 && near(regions[0].start, 1.0) && near(regions[0].end, 2.0), "accidental chord found");

    // Legacy project.
    Doc o; o.addLayer("x", 0, false); o.addNote(o.root, 60, 0, 0, 1).sel = true; o.makeParallel(o.root);
    check(o.saveLegacyProject("midied_legacy.lmproj"), "write classic project");
    Doc q; check(q.loadProject("midied_legacy.lmproj", err) && q.noteCount() == 1 && q.root.branches.size() == 1, "read classic project");
    std::remove("midied_legacy.lmproj");
}

static void testFile(const char* path) {
    Doc d; std::string err;
    auto t0 = std::chrono::steady_clock::now();
    if (!d.importMidi(path, ImportMode::Replace, err)) { std::printf("  %s: %s\n", path, err.c_str()); return; }
    const double load = ms(t0);
    std::vector<const Note*> notes; d.collectPlayed(notes);
    t0 = std::chrono::steady_clock::now();
    d.homes = { { tonal::Scale{ 8, tonal::HM }, -1.0 }, { tonal::Scale{ 11, tonal::Maj }, 1.0 } };
    const auto frames = analyze(d, false);
    const double an = ms(t0);
    t0 = std::chrono::steady_clock::now();
    std::vector<ChordRegion> regions; chordRegions(d.root, d.layers, regions);
    const double ch = ms(t0);

    t0 = std::chrono::steady_clock::now();
    const char* tmp = "midied_rt.mid";
    const bool wrote = d.exportMidi(tmp, err);
    const double wr = ms(t0);
    Doc r; const bool back = wrote && r.importMidi(tmp, ImportMode::Replace, err);
    check(back && r.noteCount() == d.noteCount(), "midi round trip keeps every note");
    check(back && near(r.beatToSec(64.0), d.beatToSec(64.0), 0.05), "midi round trip keeps the tempo");
    std::remove(tmp);
    const char* base = path; for (const char* c = path; *c; ++c) if (*c == '/' || *c == '\\') base = c + 1;
    std::printf("  %-44.44s %7zu notes %3zu layers %4zu tempos | load %6.1f ms  analyze %5.1f ms  chords %5.1f ms  write %5.1f ms\n",
                base, d.noteCount(), d.layers.size(), d.tempo.size(), load, an, ch, wr);
}

// Numbers printed by twohomes.py itself: listen() and compose() on the same input.
static void testAgainstPython() {
    using namespace tonal;
    const Homes H({ { Scale{ 8, HM }, -1.0 }, { Scale{ 11, Maj }, 1.0 } });
    const std::vector<Mask> ch = { pcs({ 8, 11, 3 }), pcs({ 11, 3, 6 }), pcs({ 3, 7, 10 }), pcs({ 3, 6, 10 }) };
    const std::vector<double> dts = { .5, 1.0, 2.0, .25 };
    const auto f = listen(H, ch, dts);
    const double want[4][4] = { { -0.976716, 0, 0.099247, 0 }, { 0.498729, 0.983630, 0.047122, 1.475445 }, { -0.275337, 0.412835, 1.989564, 0.387033 }, { -0.004974, 0.461538, 1.514720, 1.081450 } };
    for (int i = 0; i < 4; ++i) {
        check(near(f[(size_t)i].Mf, want[i][0], 1e-5), "listen Mf = python"); check(near(f[(size_t)i].S, want[i][1], 1e-5), "listen S = python");
        check(near(f[(size_t)i].e.U, want[i][2], 1e-5), "listen U = python"); check(near(f[(size_t)i].speed, want[i][3], 1e-5), "listen speed = python");
    }
    const Composed c = compose(H, ch, { -.9, .8, .8, -.3, .5 }, { 1, 1, 1, 1, 1 }, nullptr, nullptr, .15, 50);
    const std::vector<int> picks = { 0, 1, 3, 2, 3 };
    check(c.picks == picks, "compose picks = python"); check(near(c.cost, 0.17698097567324533, 1e-9), "compose cost = python");

    // analyze() on a real song gives the same numbers: real durations, at two tempos' worth of beats.
    med::Doc d;
    d.homes = { { Scale{ 8, HM }, -1.0 }, { Scale{ 11, Maj }, 1.0 } };
    d.tempo = { { 0.0, 120.0 } };   // two beats a second
    d.rebuildTime();
    const int layer = d.addLayer("x", 0, false);
    double beat = 0;
    for (size_t i = 0; i < ch.size(); ++i) {
        for (int p = 0; p < 12; ++p) if ((ch[i] >> p) & 1) d.addNote(d.root, 60 + p, layer, beat, dts[i] * 2.0);
        beat += dts[i] * 2.0;
    }
    const auto fr = med::analyze(d, false);
    check(fr.size() == 4, "analyze: one frame per chord");
    for (size_t i = 0; i < fr.size() && i < 4; ++i) {
        check(near(fr[i].dt, dts[i], 1e-9), "analyze dt is the real duration");
        check(near(fr[i].Mf, want[i][0], 1e-5), "analyze Mf = python"); check(near(fr[i].S, want[i][1], 1e-5), "analyze S = python");
    }
    // Focus: one channel, or the paper's channel per bar.
    {
        med::Doc f2; f2.homes = d.homes;
        const int a = f2.addLayer("a", 0, false), b2 = f2.addLayer("b", 0, false);
        f2.addNote(f2.root, 60, a, 0.0, 4.0); f2.addNote(f2.root, 67, b2, 0.0, 4.0);
        f2.addNote(f2.root, 62, a, 4.0, 4.0); f2.addNote(f2.root, 69, b2, 4.0, 4.0);
        check(f2.writeLayerAt(0.0) == a, "first channel writes by default");
        f2.barProps[1].writeLayer = b2;
        check(f2.writeLayerAt(5.0) == b2 && f2.writeLayerAt(1.0) == a && f2.writeLayerAt(9.0) == b2, "write channel holds from its bar on");
        const auto one2 = med::analyze(f2, false, a);
        check(!one2.empty() && one2[0].pcs == pcs({ 0 }), "focus hears one channel");
        const auto per = med::analyze(f2, false, -2);
        check(per.size() == 2 && per[0].pcs == pcs({ 0 }) && per[1].pcs == pcs({ 9 }), "focus follows the paper bar by bar");
        const auto all = med::analyze(f2, false);
        check(!all.empty() && all[0].pcs == pcs({ 0, 7 }), "no focus hears everything");
        f2.removeLayer(a);
        check(f2.barProps[1].writeLayer == 0, "write channel survives deleting a channel");
    }
    // Durations and the single-scale view.
    {
        std::vector<double> times = { 0, 1, 2, 3, 4 };
        const std::function<double(double)> want2 = [](double t) { return t < 1.5 ? -0.9 : 0.8; };
        const std::vector<Mask> four = { ch[0], ch[0], ch[1], ch[1] };
        std::vector<Emotion> em; for (Mask m : four) em.push_back(H.describe(m));
        const double before = feltError(em, times, H.homes, H.par.tau, want2, nullptr);
        const double after = stretchDurations(H, four, times, want2, nullptr, 0.25);
        check(after <= before, "stretching never raises J");
        check(times.front() == 0 && times.back() == 4, "stretching keeps the total");
        for (size_t i = 0; i + 1 < times.size(); ++i) check(times[i + 1] > times[i], "order stays");
        check(hitsPerBar(0.1) == 1 && hitsPerBar(1.23) == 2 && hitsPerBar(1.61) == 4 && hitsPerBar(2.5) == 8, "hits per bar from U");
        const Homes one({ { Scale{ 8, HM }, -1.0 } });
        const Tension sv(makeProfile(Scale{ 8, HM }, false));
        const Emotion e1 = one.describe(ch[1]);
        check(near(e1.T[0], sv(ch[1]), 1e-12) && near(e1.U, e1.T[0], 1e-12) && e1.H == 0, "one scale reads the scale view");
    }
    {
        med::Doc g; const int a = g.addLayer("a", 0, false);
        g.addNote(g.root, 60, a, 0.0, 1.0); g.addNote(g.root, 62, a, 1.0 / 3.0, 1.0);
        check(g.fitGrid(0) == 12, "triplets in 4 beats fit 12");
        g.addNote(g.root, 64, a, 2.37, 1.0);
        check(g.fitGrid(0) == 0, "an odd distance fits no grid");
        g.barProps[2].paperBpm = 90.0;
        check(g.paperBpmAt(5) == 90.0 && g.paperBpmAt(1) == 0.0 && g.bpmAt(g.bars()[5].start) == 120.0, "paper tempo never touches the MIDI");
    }
    {
        med::Doc m; const int a = m.addLayer("a", 0, false);
        m.addNote(m.root, 60, a, 0, 1).sel = true; const int id = m.makeParallel(m.root);
        med::Branch* br = m.findBranch(id);
        m.addNote(br->lanes[1], 64, a, 0, 1); m.addVariant(*br); br = m.findBranch(id);
        m.addNote(br->lanes[2], 67, a, 0, 1);
        check(m.mergeVariant(id, 2, 1) && m.findBranch(id)->lanes.size() == 2 && m.findBranch(id)->lanes[1].notes.size() == 2, "merge keeps both variants' notes");
        check(m.mergeVariant(id, 1, 0) && !m.findBranch(id) && m.noteCount() == 3, "merging the last two closes the block, no note lost");
        const int e = m.addEmptyBlock(m.root, 8.0, 12.0);
        check(m.findBranch(e) && m.findBranch(e)->lanes.size() == 2, "empty block");
        std::vector<ChordRegion> rr; Lane run;
        for (int i = 0; i < 8; ++i) run.notes.push_back(Note{ i * 0.25, 0.25, i + 1, 0, (uint8_t)(60 + i * 4 % 12), 90 });
        std::vector<Layer> oneL(1); chordRegions(run, oneL, rr);
        check(rr.empty(), "a fast run is not a chord");
    }
    // Project: everything comes back, byte for byte.
    {
        med::Doc p;
        const int a = p.addLayer("piano", 0, false, "s1"), b3 = p.addLayer("str", 48, false, "s2");
        p.layers[1].group = 3; p.layers[1].channel = 7; p.layers[0].mute = true; p.layers[1].gain = 0.37f; p.layers[0].hidden = true; p.layers[0].baseOctave = 2;
        p.addNote(p.root, 60, a, 0.125, 1.5, 33).sel = true;
        p.addNote(p.root, 70, b3, 8.0, 1.0, 77);
        const int id = p.makeParallel(p.root);
        med::Branch* br = p.findBranch(id);
        p.addNote(br->lanes[1], 64, b3, 0.125, 1.0, 55); br->listenLane = 1; br->exportLane = 0;
        br->lanes[0].notes[0].sel = true;
        const int inner = p.makeParallel(p.findBranch(id)->lanes[0]);
        p.findBranch(inner)->lanes[1].name = "éλ";
        p.homes = { { Scale{ 8, HM }, -1.0 }, { Scale{ 11, Maj }, 0.5 } }; p.params.tau = 1.25;
        p.barProps[2].grid = 12; p.barProps[2].paperBpm = 91; p.barProps[2].writeLayer = 1; p.barProps[3].scales = { Scale{ 2, Dor }, Scale{ 5, Mix } };
        p.tempo = { { 0.0, 97.5 }, { 8.0, 140.0 } }; p.meters = { { 0.0, 3, 4 }, { 12.0, 7, 8 } }; p.rebuildTime();
        p.view.folded = { id }; p.view.grid = 0.5; p.view.active = 1; p.view.position = 3.25; p.view.askBeforePlay = false; p.view.snapScale = true;
        std::string err2;
        check(p.saveProject("midied_rt1.lmid", err2), "save project");
        med::Doc q; check(q.loadProject("midied_rt1.lmid", err2), "load project");
        check(q.saveProject("midied_rt2.lmid", err2), "save again");
        const auto slurp = [](const char* f) { std::ifstream i(f, std::ios::binary); return std::string((std::istreambuf_iterator<char>(i)), std::istreambuf_iterator<char>()); };
        check(slurp("midied_rt1.lmid") == slurp("midied_rt2.lmid"), "project round trip is byte-identical");
        check(q.noteCount() == p.noteCount() && q.view.folded == p.view.folded && q.layers[1].channel == 7 && q.layers[1].group == 3, "choices, routes and view survive");
        check(q.saveProject("midied_rt1.lmid", err2) && std::filesystem::exists("midied_rt1.lmid.bak"), "the last good save is kept");
        // Add MIDI with choices: what was here stays exactly as it was.
        med::Doc src; const int x = src.addLayer("x", 0, false), y2 = src.addLayer("y", 40, false), z = src.addLayer("z", 73, false);
        src.layers[1].midiChannel = 1; src.layers[2].midiChannel = 2;
        src.addNote(src.root, 50, x, 0, 1); src.addNote(src.root, 52, y2, 1, 1); src.addNote(src.root, 54, z, 2, 1);
        check(src.exportMidi("midied_add.mid", err2), "export parts");
        std::vector<med::MidiPart> parts; double bpm0 = 0;
        check(med::Doc::scanMidi("midied_add.mid", parts, bpm0, err2) && parts.size() == 3 && parts[1].program == 40 && parts[2].notes == 1, "scan shows the channels inside");
        const size_t before = q.noteCount(); const int chBefore = q.layers[1].channel;
        std::vector<med::ImportPick> pk(3);
        pk[0].target = 0; pk[1].target = -2; pk[2].group = 5; pk[2].channel = 3;
        check(q.importMidi("midied_add.mid", med::ImportMode::Layered, err2, &pk), "add with choices");
        check(q.noteCount() == before + 2, "one left out, two added");
        check(q.layers.size() == 3 && q.layers[2].group == 5 && q.layers[2].channel == 3 && q.layers[1].channel == chBefore && q.layers[1].group == 3, "routed where asked, others untouched");
        check(q.tempo.front().bpm == 97.5, "the song's tempo stays");
        // Two instruments on one MIDI channel must not become one.
        med::Doc c2; const int k1 = c2.addLayer("a", 0, false), k2 = c2.addLayer("b", 48, false);
        c2.addNote(c2.root, 60, k1, 0, 1); c2.addNote(c2.root, 62, k2, 0, 1);
        check(c2.exportMidi("midied_clash.mid", err2), "export clash");
        check(med::Doc::scanMidi("midied_clash.mid", parts, bpm0, err2) && parts.size() == 2 && parts[0].program != parts[1].program, "instruments stay apart in a .mid");
        // Routes survive a program change on another channel.
        med::Doc rr; const int r1 = rr.addLayer("a", 0, false), r2 = rr.addLayer("b", 48, false);
        rr.layers[0].channel = 11; rr.routeLayer(r2, 16);
        check(rr.layers[(size_t)r1].channel == 11 && rr.layers[(size_t)r2].channel != 11, "routing one channel leaves the others");
        for (const char* f : { "midied_rt1.lmid", "midied_rt2.lmid", "midied_rt1.lmid.bak", "midied_add.mid", "midied_clash.mid" }) std::filesystem::remove(f);
    }
    // Merging into a channel: only real overlaps become parallel, and no note is lost.
    {
        std::string e2;
        med::Doc src2; const int s1 = src2.addLayer("in", 0, false);
        src2.addNote(src2.root, 72, s1, 1.0, 2.0); src2.addNote(src2.root, 74, s1, 8.0, 1.0);
        check(src2.exportMidi("midied_m.mid", e2), "export merge source");
        med::Doc h; const int t1 = h.addLayer("here", 0, false), t2 = h.addLayer("other", 40, false);
        h.addNote(h.root, 60, t1, 0.0, 2.0); h.addNote(h.root, 62, t1, 4.0, 1.0); h.addNote(h.root, 65, t2, 1.0, 1.0);
        std::vector<med::ImportPick> pk(1); pk[0].target = t1;
        check(h.importMidi("midied_m.mid", med::ImportMode::Layered, e2, &pk), "merge add");
        check(h.lastConflicts.size() == 1, "one overlap, one block");
        med::Branch* mb = h.lastConflicts.empty() ? nullptr : h.findBranch(h.lastConflicts[0]);
        check(mb && near(mb->start, 0.0) && near(mb->end, 3.0) && mb->lanes[0].notes.size() == 1 && mb->lanes[1].notes.size() == 1, "block holds both sides, whole notes");
        check(h.noteCount() == 5, "no note lost");
        int otherInRoot = 0; for (const med::Note& n : h.root.notes) if (n.layer == t2) ++otherInRoot;
        check(otherInRoot == 1, "other channels stay out of the block");
        {
            med::Doc two; const int c1 = two.addLayer("a", 0, false), c2 = two.addLayer("b", 40, false);
            two.addNote(two.root, 60, c1, 0, 1).sel = true; two.addNote(two.root, 62, c2, 0, 1).sel = true;
            const int id2 = two.makeParallel(two.root);
            two.addNote(two.findBranch(id2)->lanes[1], 70, c1, 0, 1); two.addNote(two.findBranch(id2)->lanes[1], 72, c2, 0, 1);
            two.settleChannel(id2, c1, 1);
            check(two.findBranch(id2) && two.root.notes.size() == 1 && two.root.notes[0].pitch == 70, "one channel settled, the block stays for the other");
            two.settleChannel(id2, c2, 2);
            check(!two.findBranch(id2) && two.noteCount() == 3, "last channel settled closes the block");
        }
        med::Doc h2; const int t3 = h2.addLayer("here", 0, false); h2.addNote(h2.root, 60, t3, 20.0, 1.0);
        std::vector<med::ImportPick> pk2(1); pk2[0].target = t3;
        check(h2.importMidi("midied_m.mid", med::ImportMode::Layered, e2, &pk2) && h2.lastConflicts.empty() && h2.noteCount() == 3, "no overlap: it just joins");
        med::Doc h3; h3.addLayer("here", 0, false); h3.addNote(h3.root, 60, 0, 1.0, 1.0);
        check(h3.importMidi("midied_m.mid", med::ImportMode::Layered, e2) && h3.lastConflicts.empty(), "a new channel never conflicts");
        std::filesystem::remove("midied_m.mid");
    }
    {
        std::set<uint32_t> cols; for (int i = 0; i < 64; ++i) cols.insert(layerColor(i));
        check(cols.size() == 64, "every layer its own colour");
        med::Doc v; v.addLayer("a", 0, false); const int hid = v.addLayer("b", 0, false);
        v.layers[(size_t)hid].hidden = true; v.layers[(size_t)hid].editing = false;
        v.addNote(v.root, 60, 0, 0, 1).sel = true;
        v.moveSelectedToLayer(hid);
        check(!v.layers[(size_t)hid].hidden && v.layers[(size_t)hid].editing && v.root.notes[0].layer == hid, "sending notes reveals the channel");
    }
    // Selection actions, ranged MIDI export.
    {
        med::Doc s; const int a = s.addLayer("a", 0, false);
        s.addNote(s.root, 60, a, 1.1, 1.0, 100).sel = true; s.addNote(s.root, 70, a, 9.0, 1.0, 100);
        s.transposeSelected(12); s.quantizeSelected(0.5); s.lengthenSelected(1.0); s.velocitySelected(-30); s.shiftSelected(-5.0);
        const med::Note& n0 = s.root.notes[0];
        check(n0.pitch == 72 && near(n0.start, 0.0) && near(n0.len, 2.0) && n0.vel == 70, "actions change the selection");
        check(s.root.notes[1].pitch == 70 && near(s.root.notes[1].start, 9.0), "and only the selection");
        std::string e3; std::vector<med::MidiPart> pp; double bb;
        check(s.exportMidi("midied_r.mid", e3, 8.0, 12.0) && med::Doc::scanMidi("midied_r.mid", pp, bb, e3) && pp.size() == 1 && pp[0].notes == 1, "a time range exports only what starts in it");
        med::Doc rd; check(rd.importMidi("midied_r.mid", med::ImportMode::Replace, e3) && near(rd.root.notes[0].start, 1.0), "and starts at the range");
        std::filesystem::remove("midied_r.mid");
    }
    // Sample-rate conversion keeps pitch and length, and adds nothing audible.
    {
        const int from = 48000; const double hz = 1000.0, pi2 = 6.283185307179586;
        std::vector<float> in(from * 2);
        for (int i = 0; i < from; ++i) in[(size_t)i * 2] = in[(size_t)i * 2 + 1] = (float)(0.5 * std::sin(pi2 * hz * i / from));
        for (int to : { 44100, 96000, 22050 }) {
            const auto out = med::resampleStereo(in, from, to);
            check(std::abs((int)(out.size() / 2) - to) <= 1, "resample keeps the length");
            double err = 0, pow = 0;
            for (int i = to / 4; i < to / 2; ++i) { const double want = 0.5 * std::sin(pi2 * hz * i / to); const double e = out[(size_t)i * 2] - want; err += e * e; pow += want * want; }
            check(10 * std::log10(pow / std::max(err, 1e-30)) > 80.0, "resample is clean to -80 dB");
        }
    }
    // Amp override: kept, played, and only on what was selected.
    {
        std::string e4;
        med::Doc a; const int l = a.addLayer("a", 0, false);
        a.addNote(a.root, 60, l, 0, 1, 100).sel = true; a.addNote(a.root, 62, l, 1, 1, 100);
        a.ampSelected(0.5f);
        check(a.root.notes[0].playVel() == 50 && a.root.notes[1].playVel() == 100, "amp changes the selected note only");
        check(a.saveProject("midied_a.lmid", e4), "save amp");
        med::Doc b; check(b.loadProject("midied_a.lmid", e4) && b.root.notes[0].amp == 0.5f && b.root.notes[1].amp == 1.0f, "amp survives the project");
        a.root.notes[1].amp = 3.0f; check(a.root.notes[1].playVel() == 127, "velocity tops out at full");
        std::filesystem::remove("midied_a.lmid"); std::filesystem::remove("midied_a.lmid.bak");
    }
    // Splitting a held chord into two steps changes nothing: the integral is exact.
    const auto one = listen(H, { ch[0], ch[1] }, { 1.0, 3.0 });
    const auto two = listen(H, { ch[0], ch[1], ch[1] }, { 1.0, 1.0, 2.0 });
    check(near(one[1].Mf, two[2].Mf, 1e-12), "e^(-dt/tau) composes over durations");
    check(near(std::exp(-1.0 / Params{}.tau), 0.25, 1e-12), "old belief keeps 25% per second");
    // Scale moves keep degrees.
    check(moveToScale(64, Scale{ 0, Maj }, Scale{ 0, Min }) == 63, "E in C major becomes Eb in C minor");
    check(moveToScale(60, Scale{ 0, Maj }, Scale{ 2, Maj }) == 62, "C major to D major");
    check(degreeLabel(moveToScale(69, Scale{ 0, Maj }, Scale{ 9, HM }) % 12, Scale{ 9, HM }) == degreeLabel(69 % 12, Scale{ 0, Maj }), "same mark on paper");
}

int main(int argc, char** argv) {
    testTonal();
    testAgainstPython();
    testDoc();
    for (int i = 1; i < argc; ++i) testFile(argv[i]);
    std::printf(failures ? "%d CHECK(S) FAILED\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
