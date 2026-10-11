// Theory.cpp
#include "Theory.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>

namespace wr {

const int kOpenString[kStrings] = { 40, 45, 50, 55, 59, 64 };

// ── Catalogues ───────────────────────────────────────────────────────────
const std::vector<ScaleDef>& scales() {
    static const std::vector<ScaleDef> v = {
        // Major / minor families
        { "Major & Minor", "Major (Ionian)",          {0,2,4,5,7,9,11}, {} },
        { "Major & Minor", "Natural Minor (Aeolian)", {0,2,3,5,7,8,10}, {} },
        { "Major & Minor", "Harmonic Minor",          {0,2,3,5,7,8,11}, {} },
        { "Major & Minor", "Melodic Minor",           {0,2,3,5,7,9,11}, {0,2,3,5,7,8,10} },   // up raised, down natural
        { "Major & Minor", "Harmonic Major",          {0,2,4,5,7,8,11}, {} },
        // Modes of the major scale
        { "Modes", "Dorian",      {0,2,3,5,7,9,10}, {} },
        { "Modes", "Phrygian",    {0,1,3,5,7,8,10}, {} },
        { "Modes", "Lydian",      {0,2,4,6,7,9,11}, {} },
        { "Modes", "Mixolydian",  {0,2,4,5,7,9,10}, {} },
        { "Modes", "Locrian",     {0,1,3,5,6,8,10}, {} },
        // Pentatonic & blues
        { "Pentatonic & Blues", "Major Pentatonic", {0,2,4,7,9},     {} },
        { "Pentatonic & Blues", "Minor Pentatonic", {0,3,5,7,10},    {} },
        { "Pentatonic & Blues", "Blues",            {0,3,5,6,7,10},  {} },
        { "Pentatonic & Blues", "Major Blues",      {0,2,3,4,7,9},   {} },
        // Symmetric & exotic
        { "Exotic", "Whole Tone",         {0,2,4,6,8,10},        {} },
        { "Exotic", "Diminished (W-H)",   {0,2,3,5,6,8,9,11},    {} },
        { "Exotic", "Phrygian Dominant",  {0,1,4,5,7,8,10},      {} },
        { "Exotic", "Hungarian Minor",    {0,2,3,6,7,8,11},      {} },
        { "Exotic", "Double Harmonic",    {0,1,4,5,7,8,11},      {} },
        { "Exotic", "Chromatic",          {0,1,2,3,4,5,6,7,8,9,10,11}, {} },
    };
    return v;
}

const std::vector<ChordDef>& chords() {
    static const std::vector<ChordDef> v = {
        // Triads
        { "Triads", "Major",       "",     {0,4,7} },
        { "Triads", "Minor",       "m",    {0,3,7} },
        { "Triads", "Diminished",  "dim",  {0,3,6} },
        { "Triads", "Augmented",   "aug",  {0,4,8} },
        { "Triads", "Sus2",        "sus2", {0,2,7} },
        { "Triads", "Sus4",        "sus4", {0,5,7} },
        { "Triads", "Power (5)",   "5",    {0,7} },
        // Sevenths
        { "Sevenths", "Major 7",        "maj7",  {0,4,7,11} },
        { "Sevenths", "Dominant 7",     "7",     {0,4,7,10} },
        { "Sevenths", "Minor 7",        "m7",    {0,3,7,10} },
        { "Sevenths", "Minor-Major 7",  "mMaj7", {0,3,7,11} },
        { "Sevenths", "Half-diminished","m7b5",  {0,3,6,10} },
        { "Sevenths", "Diminished 7",   "dim7",  {0,3,6,9} },
        { "Sevenths", "7sus4",          "7sus4", {0,5,7,10} },
        { "Sevenths", "Augmented 7",    "aug7",  {0,4,8,10} },
        // Extended & colour
        { "Extended", "Sixth",          "6",     {0,4,7,9} },
        { "Extended", "Minor 6",        "m6",    {0,3,7,9} },
        { "Extended", "Add9",           "add9",  {0,4,7,14} },
        { "Extended", "Minor Add9",     "madd9", {0,3,7,14} },
        { "Extended", "Dominant 9",     "9",     {0,4,7,10,14} },
        { "Extended", "Major 9",        "maj9",  {0,4,7,11,14} },
        { "Extended", "Minor 9",        "m9",    {0,3,7,10,14} },
        { "Extended", "7#9 (Hendrix)",  "7#9",   {0,4,7,10,15} },
    };
    return v;
}

static int chordByName(const char* name) {
    const auto& c = chords();
    for (size_t i = 0; i < c.size(); ++i) if (std::strcmp(c[i].name, name) == 0) return (int)i;
    return 0;
}

const std::vector<ProgDef>& progressions() {
    static std::vector<ProgDef> v;
    if (!v.empty()) return v;
    const int MAJ = chordByName("Major"),   MIN = chordByName("Minor"),
              DOM = chordByName("Dominant 7"), MA7 = chordByName("Major 7"),
              MI7 = chordByName("Minor 7"), DIM = chordByName("Diminished"),
              HDM = chordByName("Half-diminished"), SU4 = chordByName("Sus4");
    (void)SU4;
    // ── Major key ──
    v.push_back({ "Pop", "I - V - vi - IV", false,
        { {0,MAJ,"I"}, {7,MAJ,"V"}, {9,MIN,"vi"}, {5,MAJ,"IV"} } });
    v.push_back({ "Pop", "vi - IV - I - V", false,
        { {9,MIN,"vi"}, {5,MAJ,"IV"}, {0,MAJ,"I"}, {7,MAJ,"V"} } });
    v.push_back({ "Pop", "I - vi - IV - V (50s)", false,
        { {0,MAJ,"I"}, {9,MIN,"vi"}, {5,MAJ,"IV"}, {7,MAJ,"V"} } });
    v.push_back({ "Pop", "IV - I - V - vi", false,
        { {5,MAJ,"IV"}, {0,MAJ,"I"}, {7,MAJ,"V"}, {9,MIN,"vi"} } });
    v.push_back({ "Pop", "Canon (I V vi iii IV I IV V)", false,
        { {0,MAJ,"I"}, {7,MAJ,"V"}, {9,MIN,"vi"}, {4,MIN,"iii"},
          {5,MAJ,"IV"}, {0,MAJ,"I"}, {5,MAJ,"IV"}, {7,MAJ,"V"} } });
    v.push_back({ "Rock & Folk", "I - IV - V", false,
        { {0,MAJ,"I"}, {5,MAJ,"IV"}, {7,MAJ,"V"} } });
    v.push_back({ "Rock & Folk", "I - IV - V - IV", false,
        { {0,MAJ,"I"}, {5,MAJ,"IV"}, {7,MAJ,"V"}, {5,MAJ,"IV"} } });
    v.push_back({ "Rock & Folk", "I - bVII - IV - I", false,
        { {0,MAJ,"I"}, {10,MAJ,"bVII"}, {5,MAJ,"IV"}, {0,MAJ,"I"} } });
    v.push_back({ "Jazz", "ii7 - V7 - Imaj7", false,
        { {2,MI7,"ii7"}, {7,DOM,"V7"}, {0,MA7,"Imaj7"} } });
    v.push_back({ "Jazz", "Imaj7 - vi7 - ii7 - V7", false,
        { {0,MA7,"Imaj7"}, {9,MI7,"vi7"}, {2,MI7,"ii7"}, {7,DOM,"V7"} } });
    v.push_back({ "Jazz", "iii7 - vi7 - ii7 - V7 - Imaj7", false,
        { {4,MI7,"iii7"}, {9,MI7,"vi7"}, {2,MI7,"ii7"}, {7,DOM,"V7"}, {0,MA7,"Imaj7"} } });
    v.push_back({ "Blues", "12-Bar Blues", false,
        { {0,DOM,"I7"}, {0,DOM,"I7"}, {0,DOM,"I7"}, {0,DOM,"I7"},
          {5,DOM,"IV7"}, {5,DOM,"IV7"}, {0,DOM,"I7"}, {0,DOM,"I7"},
          {7,DOM,"V7"}, {5,DOM,"IV7"}, {0,DOM,"I7"}, {7,DOM,"V7"} } });
    v.push_back({ "Blues", "Quick-Change Blues (4 bars)", false,
        { {0,DOM,"I7"}, {5,DOM,"IV7"}, {0,DOM,"I7"}, {7,DOM,"V7"} } });
    // ── Minor key ──
    v.push_back({ "Minor", "i - VI - III - VII", true,
        { {0,MIN,"i"}, {8,MAJ,"VI"}, {3,MAJ,"III"}, {10,MAJ,"VII"} } });
    v.push_back({ "Minor", "i - iv - v", true,
        { {0,MIN,"i"}, {5,MIN,"iv"}, {7,MIN,"v"} } });
    v.push_back({ "Minor", "i - VII - VI - V (Andalusian)", true,
        { {0,MIN,"i"}, {10,MAJ,"VII"}, {8,MAJ,"VI"}, {7,MAJ,"V"} } });
    v.push_back({ "Minor", "i - iv - VII - III", true,
        { {0,MIN,"i"}, {5,MIN,"iv"}, {10,MAJ,"VII"}, {3,MAJ,"III"} } });
    v.push_back({ "Minor", "iio - V7 - i", true,
        { {2,HDM,"ii-o"}, {7,DOM,"V7"}, {0,MIN,"i"} } });
    v.push_back({ "Minor", "i - VI - VII", true,
        { {0,MIN,"i"}, {8,MAJ,"VI"}, {10,MAJ,"VII"} } });
    (void)DIM;
    return v;
}

// ── Names ────────────────────────────────────────────────────────────────
static const char* kRoot[12]   = {"C","C#","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
static const char* kSharps[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
static const char* kFlats[12]  = {"C","Db","D","Eb","E","F","Gb","G","Ab","A","Bb","B"};

const char* rootName(int pc) { return kRoot[((pc % 12) + 12) % 12]; }
std::string pcName(int pc, bool flats) {
    pc = ((pc % 12) + 12) % 12;
    return flats ? kFlats[pc] : kSharps[pc];
}
std::string midiToNoteName(int midi) {
    return std::string("note_") + kSharps[pcOf(midi)] + std::to_string(midi / 12 - 1);
}

int noteNameToMidi(const std::string& nameIn) {
    std::string s = nameIn;
    if (s.rfind("note_", 0) == 0) s = s.substr(5);
    if (s.empty()) return -1;
    int pc;
    switch (std::toupper((unsigned char)s[0])) {
        case 'C': pc = 0; break;  case 'D': pc = 2; break;  case 'E': pc = 4; break;
        case 'F': pc = 5; break;  case 'G': pc = 7; break;  case 'A': pc = 9; break;
        case 'B': pc = 11; break; default: return -1;
    }
    size_t i = 1;
    while (i < s.size() && (s[i] == '#' || s[i] == 'b')) { pc += (s[i] == '#') ? 1 : -1; ++i; }
    if (i >= s.size()) return -1;
    char* end = nullptr;
    long oct = std::strtol(s.c_str() + i, &end, 10);
    if (end == s.c_str() + i) return -1;
    return 12 * ((int)oct + 1) + pc;
}

// ── Guitar fingering ─────────────────────────────────────────────────────
std::vector<FretPos> fingerMelody(const std::vector<int>& midi) {
    const size_t n = midi.size();
    std::vector<std::vector<FretPos>> cand(n);
    for (size_t i = 0; i < n; ++i)
        for (int s = 0; s < kStrings; ++s) {
            int f = midi[i] - kOpenString[s];
            if (f >= 0 && f <= kGuitarFrets) cand[i].push_back({s, f});
        }
    std::vector<FretPos> out(n, FretPos{-1, 0});
    if (n == 0) return out;
    // Viterbi over the candidate positions.
    std::vector<std::vector<double>> cost(n);
    std::vector<std::vector<int>> from(n);
    auto local = [](const FretPos& p) { return (p.fret > 12 ? 2.0 : 0.0) + (p.fret == 0 ? -0.4 : 0.0) + 0.04 * p.fret; };
    auto move  = [](const FretPos& a, const FretPos& b) {
        int fa = a.fret == 0 ? b.fret : a.fret, fb = b.fret == 0 ? a.fret : b.fret;   // open strings don't move the hand
        return 1.0 * std::abs(fa - fb) + 0.55 * std::abs(a.string - b.string);
    };
    for (size_t i = 0; i < n; ++i) {
        cost[i].assign(cand[i].size(), 1e18);
        from[i].assign(cand[i].size(), -1);
        for (size_t c = 0; c < cand[i].size(); ++c) {
            if (i == 0) { cost[i][c] = local(cand[i][c]); continue; }
            for (size_t p = 0; p < cand[i-1].size(); ++p) {
                double v = cost[i-1][p] + move(cand[i-1][p], cand[i][c]) + local(cand[i][c]);
                if (v < cost[i][c]) { cost[i][c] = v; from[i][c] = (int)p; }
            }
            if (cand[i-1].empty()) cost[i][c] = local(cand[i][c]);
        }
    }
    // Backtrack from the cheapest end (skipping notes with no candidates).
    int cur = -1;
    for (int i = (int)n - 1; i >= 0; --i) {
        if (cand[i].empty()) { cur = -1; continue; }
        if (cur < 0) {
            double best = 1e19;
            for (size_t c = 0; c < cand[i].size(); ++c) if (cost[i][c] < best) { best = cost[i][c]; cur = (int)c; }
        }
        out[i] = cand[i][cur];
        cur = from[i][cur];
        if (cur < 0 && i > 0 && !cand[i-1].empty()) {
            double best = 1e19;
            for (size_t c = 0; c < cand[i-1].size(); ++c) if (cost[i-1][c] < best) { best = cost[i-1][c]; cur = (int)c; }
        }
    }
    return out;
}

std::vector<FretPos> fingerChord(int rootPc, const std::vector<int>& intervals) {
    uint16_t chordPcs = 0, fifthBit = 0;
    for (int iv : intervals) chordPcs |= (uint16_t)(1u << ((rootPc + iv) % 12));
    std::set<int> pcSet; for (int iv : intervals) pcSet.insert(iv % 12);
    uint16_t required = chordPcs;
    if (pcSet.size() >= 4 && pcSet.count(7)) {
        fifthBit = (uint16_t)(1u << ((rootPc + 7) % 12));
        required = (uint16_t)(required & ~fifthBit);          // the 5th may be left out of a 7th/9th chord
    }
    const int need = std::min<int>(3, (int)pcSet.size());     // power chords need only two strings

    struct Best { double score = -1e18; int fret[kStrings]; } best;
    int fret[kStrings];
    std::fill(fret, fret + kStrings, -1);

    std::function<void(int)> dfs;
    dfs = [&](int s) {
        if (s == kStrings) {
            uint16_t have = 0; int sounded = 0, lowest = -1;
            int minF = 99, maxF = -1, fretted = 0, atMin = 0;
            for (int i = 0; i < kStrings; ++i) {
                if (fret[i] < 0) continue;
                have |= (uint16_t)(1u << pcOf(kOpenString[i] + fret[i]));
                ++sounded; if (lowest < 0) lowest = i;
                if (fret[i] > 0) { ++fretted; minF = std::min(minF, fret[i]); maxF = std::max(maxF, fret[i]); }
            }
            if (sounded < need) return;
            if ((have & required) != required) return;
            if (have & ~chordPcs) return;
            for (int i = 0; i < kStrings; ++i) if (fret[i] == minF) ++atMin;
            if (fretted && maxF - minF > 3) return;
            int fingers = fretted;
            if (atMin >= 2) fingers = fretted - atMin + 1;       // a barre is one finger
            if (fingers > 4) return;
            double sc = 4.0 * sounded - 7.0 * std::max(0, fingers - 1) - 0.9 * (fretted ? (minF + maxF) * 0.5 : 0.0);
            if (pcOf(kOpenString[lowest] + fret[lowest]) == rootPc) sc += 22.0;      // root in the bass
            for (int i = lowest; i < kStrings; ++i) {                                  // no muted holes inside the shape
                if (fret[i] >= 0) continue;
                bool soundedAbove = false; for (int j = i + 1; j < kStrings; ++j) if (fret[j] >= 0) soundedAbove = true;
                if (soundedAbove) sc -= 14.0;
            }
            if (sc > best.score) { best.score = sc; std::copy(fret, fret + kStrings, best.fret); }
            return;
        }
        fret[s] = -1; dfs(s + 1);                                  // muted
        for (int f = 0; f <= 12; ++f) {
            if (!(chordPcs & (1u << pcOf(kOpenString[s] + f)))) continue;
            fret[s] = f; dfs(s + 1);
        }
        fret[s] = -1;
    };
    dfs(0);

    std::vector<FretPos> out;
    if (best.score > -1e17)
        for (int i = 0; i < kStrings; ++i) if (best.fret[i] >= 0) out.push_back({i, best.fret[i]});
    return out;
}

// ── Exercise generation ──────────────────────────────────────────────────
static bool keyUsesFlats(int root, bool minor) {
    if (!minor) return root == 5 || root == 10 || root == 3 || root == 8 || root == 1;
    return root == 2 || root == 7 || root == 0 || root == 5 || root == 10 || root == 3;
}

static int baseRootMidi(int rootPc, Instrument ins) {
    if (ins == Instrument::Guitar) return 48 + rootPc - (rootPc >= 7 ? 12 : 0);   // 43..54
    return 60 + rootPc - (rootPc >= 6 ? 12 : 0);                                  // 54..65
}

static Step makeNoteStep(int midi, bool flats, const std::string& degree) {
    Step s;
    s.midi = { midi };
    s.pcMask = (uint16_t)(1u << pcOf(midi));
    s.label = pcName(pcOf(midi), flats);
    s.sublabel = degree;
    return s;
}

static Step makeChordStep(int rootMidi, const ChordDef& def, bool flats, const std::string& sub) {
    Step s;
    for (int iv : def.intervals) s.midi.push_back(rootMidi + iv);
    std::sort(s.midi.begin(), s.midi.end());
    uint16_t all = 0;
    std::set<int> ivs; for (int iv : def.intervals) ivs.insert(iv % 12);
    for (int iv : def.intervals) all |= (uint16_t)(1u << pcOf(rootMidi + iv));
    s.pcMask = all;
    if (ivs.size() >= 4 && ivs.count(7)) {
        uint16_t fifth = (uint16_t)(1u << pcOf(rootMidi + 7));
        s.pcMask = (uint16_t)(all & ~fifth);
        s.optionalMask = fifth;
    }
    s.label = pcName(pcOf(rootMidi), flats) + def.symbol;
    s.sublabel = sub;
    return s;
}

static void voiceLead(std::vector<Step>& steps, double firstTarget) {
    double prev = firstTarget;
    for (auto& st : steps) {
        std::vector<int> best = st.midi;
        double bestD = 1e9;
        std::vector<int> cur = st.midi;
        for (size_t inv = 0; inv < st.midi.size(); ++inv) {
            for (int shift = -12; shift <= 12; shift += 12) {
                double mean = 0; for (int m : cur) mean += m + shift;
                mean /= (double)cur.size();
                double d = std::fabs(mean - prev);
                if (d < bestD) { bestD = d; best = cur; for (int& m : best) m += shift; }
            }
            std::rotate(cur.begin(), cur.begin() + 1, cur.end());
            cur.back() += 12;
        }
        std::sort(best.begin(), best.end());
        st.midi = best;
        double mean = 0; for (int m : best) mean += m; prev = mean / (double)best.size();
    }
}

Exercise makeExercise(const ExerciseRequest& rq) {
    Exercise ex;
    ex.mode = rq.mode;
    ex.root = ((rq.root % 12) + 12) % 12;

    if (rq.mode == Mode::Scales) {
        const auto& sc = scales()[(size_t)std::clamp<int>(rq.scaleIndex, 0, (int)scales().size() - 1)];
        const bool minorish = sc.up.size() > 2 && sc.up[2] == 3;
        const bool flats = keyUsesFlats(ex.root, minorish);
        const int base = baseRootMidi(ex.root, rq.instrument);
        std::vector<int> up, down;
        for (int iv : sc.up) up.push_back(base + iv);
        up.push_back(base + 12);
        const std::vector<int>& dform = sc.down.empty() ? sc.up : sc.down;
        for (int iv : dform) down.push_back(base + iv);
        down.push_back(base + 12);
        std::reverse(down.begin(), down.end());                      // top -> root
        std::vector<int> seq;
        const char* dirName = "ascending";
        if (rq.direction == Direction::Up) seq = up;
        else if (rq.direction == Direction::Down) { seq = down; dirName = "descending"; }
        else { seq = up; seq.insert(seq.end(), down.begin() + 1, down.end()); dirName = "up & down"; }
        const int n = (int)sc.up.size();
        for (size_t i = 0; i < seq.size(); ++i) {
            // degree number relative to the root: count scale tones from base
            int rel = seq[i] - base, deg = 0;
            for (int d = 0; d < n; ++d) if (sc.up[(size_t)d] == rel % 12 || (!sc.down.empty() && sc.down[(size_t)d] == rel % 12)) deg = d + 1;
            if (rel == 12) deg = 1;
            ex.steps.push_back(makeNoteStep(seq[i], flats, std::to_string(deg == 0 ? 1 : deg)));
        }
        ex.title = pcName(ex.root, flats) + " " + sc.name;
        ex.subtitle = std::string(dirName) + " - " + std::to_string(seq.size()) + " notes";
        ex.beatsPerStep = 1;
        ex.usesBpm = true;
        ex.rootsUsed = { ex.root };
    }
    else if (rq.mode == Mode::Chords) {
        const auto& cd = chords()[(size_t)std::clamp<int>(rq.chordIndex, 0, (int)chords().size() - 1)];
        const bool flats = keyUsesFlats(ex.root, false);
        const int rootMidi = (rq.instrument == Instrument::Guitar ? 48 : 48) + ex.root - (ex.root >= 8 ? 12 : 0);
        Step st = makeChordStep(rootMidi, cd, flats, cd.name);
        if (rq.instrument == Instrument::Guitar) {
            auto pos = fingerChord(ex.root, cd.intervals);
            if (!pos.empty()) {
                st.midi.clear();
                for (auto& p : pos) st.midi.push_back(kOpenString[p.string] + p.fret);
                std::sort(st.midi.begin(), st.midi.end());
            }
        }
        ex.steps.push_back(st);
        ex.title = st.label;
        ex.subtitle = pcName(ex.root, flats) + " " + cd.name;
        ex.beatsPerStep = 0;
        ex.usesBpm = false;                                           // a single chord has no tempo
        ex.rootsUsed = { ex.root };
    }
    else {
        const auto& pg = progressions()[(size_t)std::clamp<int>(rq.progIndex, 0, (int)progressions().size() - 1)];
        const bool flats = keyUsesFlats(ex.root, pg.minorKey);
        std::string roman;
        for (const auto& ps : pg.steps) {
            const auto& cd = chords()[(size_t)ps.chord];
            const int cr = (ex.root + ps.offset) % 12;
            const int rootMidi = 48 + cr - (cr >= 8 ? 12 : 0);
            ex.steps.push_back(makeChordStep(rootMidi, cd, keyUsesFlats(ex.root, pg.minorKey) || flats, ps.roman));
            ex.steps.back().label = pcName(cr, flats) + cd.symbol;
            roman += (roman.empty() ? "" : " - ") + std::string(ps.roman);
            ex.rootsUsed.push_back(cr);
        }
        if (rq.instrument == Instrument::Piano) voiceLead(ex.steps, 57.0);
        else {
            for (size_t i = 0; i < pg.steps.size(); ++i) {
                const auto& cd = chords()[(size_t)pg.steps[i].chord];
                auto pos = fingerChord(ex.rootsUsed[i], cd.intervals);
                if (pos.empty()) continue;
                ex.steps[i].midi.clear();
                for (auto& p : pos) ex.steps[i].midi.push_back(kOpenString[p.string] + p.fret);
                std::sort(ex.steps[i].midi.begin(), ex.steps[i].midi.end());
            }
        }
        ex.title = std::string(pg.name);
        ex.subtitle = std::string("in ") + pcName(ex.root, flats) + (pg.minorKey ? " minor" : " major") + "  -  " + roman;
        ex.beatsPerStep = 2;
        ex.usesBpm = true;
    }
    return ex;
}

} // namespace wr
