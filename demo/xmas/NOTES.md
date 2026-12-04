# What was played in the demos

All demos are a synthetic plucked string (Karplus-Strong) at 48 kHz through the LEPP amp, made by
`amp_bench.exe <folder> xmas` (tests/amp_bench.cpp, mode "xmas"). Standard tuning; MIDI note numbers in brackets.

## under_00 .. under_04: the low riff and two chords (7 s)

| Time | What | Notes | Tab (low E string first) |
|---|---|---|---|
| 0.20 s | riff, one note every 0.45 s | E2 (40), G2 (43), A2 (45), G2 (43), E2 (40) | low E string: 0 - 3 - 5 - 3 - 0 |
| 2.60 s | open E major, strummed down (30 ms a string), rings 2 s | E2 B2 E3 G#3 B3 E4 (40 47 52 56 59 64) | 0 2 2 1 0 0 |
| 4.70 s | A minor, strummed down, rings 2.2 s | A2 E3 A3 C4 E4 (45 52 57 60 64) | x 0 2 2 1 0 |

```
e|--------------------------0----------0-----|
B|--------------------------0----------1-----|
G|--------------------------1----------2-----|
D|--------------------------2----------2-----|
A|--------------------------2----------0-----|
E|--0----3----5----3----0---0----------x-----|
```

- under_01: UNDERTONE, ADD Octave, LEVEL 0.8
- under_02: ADD + 1/5 (four undertones: f/2, f/3, f/4, f/5)
- under_03: ADD Octave, ENVELOPE 0.7 (the undertones bloom)
- under_04: UNDERTONE, then the overdrive (DIST type, DRIVE 7)

## under_05 and every xmas_ demo with "jingle": Jingle Bells, its first phrase (C major, 6.5 s)

A crotchet (quarter note) = 0.36 s (about 167 BPM).

| Notes | E4 E4 E4 | E4 E4 E4 | E4 G4 C4 D4 | E4 |
|---|---|---|---|---|
| Lengths | 1/4 1/4 1/2 | 1/4 1/4 1/2 | 1/4 1/4 dotted 1/4, 1/8 | whole |

```
e|--0--0--0----0--0--0----0--3--------------0-----|
B|---------------------------------1--3-----------|
```
(E4 = open high E; G4 = high E 3rd fret; C4 = B string 1st fret; D4 = B string 3rd fret.)

## The others

- xmas_07, xmas_08 (SNOWFALL): G4 (67) held 3.2 s from 0.2 s, then E4 (64) held 3.2 s from 3.6 s.
  Tab: high E string 3rd fret, then open high E. The hidden voice walks under each held note.
- xmas_09 (FROST, chord): Cmaj7 strummed twice (0.2 s and 3.0 s): C3 E3 G3 B3 E4 (48 52 55 59 64).
  Tab: x 3 2 0 0 0.
