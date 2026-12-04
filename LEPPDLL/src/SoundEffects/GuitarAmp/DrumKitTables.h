// DrumKitTables.h -- what the DRUMS pedal and its screen share: the drum kinds, and the ordered list of every rhythm a bar can hold.
//
// The two knobs of a drum (and of the metronome's accents): HITS = how many hits in the bar (0 .. GRID), PATTERN = which of the
// C(GRID, HITS) ways to place them. The ways are ordered so that turning PATTERN goes from the most even to the most bunched:
//   GRID 6, HITS 3:  P0 X_X_X_   P1 _X_X_X   ...   X__X_X ...   last XXX___ (and its shifts)
// The order: first by how uneven the gaps between the hits are (the spread of the gaps around GRID / HITS, round the bar), then the
// ones whose hits come earlier first (so each pattern's version on the downbeat comes before its shifts). Every one of the 2^GRID
// patterns is reached by exactly one (HITS, PATTERN). GRID is 1 .. 16 steps; one step is one beat of the BPM.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace drumkit {

constexpr int kMaxGrid = 16;
constexpr int kSlots = 8;          // drums a kit can hold (the metronome is its own)
constexpr int kMaxPattern = 12870; // C(16, 8): the most patterns any (GRID, HITS) has

struct Table { std::vector<uint16_t> masks[kMaxGrid + 1][kMaxGrid + 1]; };   // [grid][hits] -> the patterns, in knob order; bit i = step i

inline const Table& table() {
    static const Table t = [] {
        Table r;
        for (int N = 1; N <= kMaxGrid; ++N) {
            struct E { uint32_t score; uint32_t late; uint16_t m; };
            std::vector<E> e[kMaxGrid + 1];
            for (uint32_t m = 0; m < (1u << N); ++m) {
                int pos[kMaxGrid], k = 0;
                for (int i = 0; i < N; ++i) if (m >> i & 1u) pos[k++] = i;
                uint32_t score = 0;   // the gaps' spread, times k^2 so it is a whole number (exact ties, so the order is the same everywhere)
                if (k >= 2) for (int j = 0; j < k; ++j) { const int gap = (j + 1 < k ? pos[j + 1] : pos[0] + N) - pos[j], d = gap * k - N; score += (uint32_t)(d * d); }
                uint32_t late = 0; for (int i = 0; i < N; ++i) if (!(m >> i & 1u)) late |= 1u << (N - 1 - i);   // smaller = hits earlier
                e[k].push_back({ score, late, (uint16_t)m });
            }
            for (int k = 0; k <= N; ++k) {
                std::sort(e[k].begin(), e[k].end(), [](const E& a, const E& b) { return a.score != b.score ? a.score < b.score : a.late < b.late; });
                r.masks[N][k].reserve(e[k].size());
                for (const E& x : e[k]) r.masks[N][k].push_back(x.m);
            }
        }
        return r;
    }();
    return t;
}
inline int clampGrid(float g) { return std::clamp((int)(g + 0.5f), 1, kMaxGrid); }
inline int clampHits(float h, int grid) { return std::clamp((int)(h + 0.5f), 0, grid); }
inline int patternCount(int grid, int hits) { return (int)table().masks[grid][hits].size(); }
inline int clampPattern(float p, int grid, int hits) { return std::clamp((int)(p + 0.5f), 0, patternCount(grid, hits) - 1); }
inline uint16_t mask(int grid, int hits, int pattern) { const auto& v = table().masks[grid][hits]; return v[(size_t)std::clamp(pattern, 0, (int)v.size() - 1)]; }
// where a mask sits in the order: the (HITS, PATTERN) that make it (the screen sets the knobs from a pattern typed in by steps)
inline int indexOf(int grid, uint16_t m) {
    int hits = 0; for (int i = 0; i < grid; ++i) hits += m >> i & 1;
    const auto& v = table().masks[grid][hits];
    for (size_t i = 0; i < v.size(); ++i) if (v[i] == m) return (int)i;
    return 0;
}

// ── The kinds of drum (0 = an empty slot) ──
enum Kind { None = 0, Kick, Snare, Rimshot, SideStick, TomHigh, TomMid, TomFloor, HatClosed, HatPedal, HatOpen, Crash, Ride, RideBell, Cowbell, Clap, Jingle, kKinds };
inline const char* kindName(int k) {
    static const char* const n[kKinds] = { "EMPTY", "KICK", "SNARE", "RIMSHOT", "SIDE STICK", "HIGH TOM", "MID TOM", "FLOOR TOM",
                                           "HAT CLOSED", "HAT PEDAL", "HAT OPEN", "CRASH", "RIDE", "RIDE BELL", "COWBELL", "CLAP", "JINGLE" };
    return n[std::clamp(k, 0, kKinds - 1)];
}
inline int defaultNote(int k) {   // the note (MIDI) each kind is tuned to when added: the head's fundamental, or a metal's base
    static const int n[kKinds] = { 60, 31, 55, 55, 60, 50, 45, 40, 67, 67, 67, 65, 62, 74, 73, 60, 84 };
    return n[std::clamp(k, 0, kKinds - 1)];
}
inline void noteName(int midi, char* out, size_t cap) {
    static const char* const nn[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int m = std::clamp(midi, 0, 127);
    std::snprintf(out, cap, "%s%d", nn[m % 12], m / 12 - 1);
}
constexpr int kNoteLo = 24, kNoteHi = 96;

} // namespace drumkit
