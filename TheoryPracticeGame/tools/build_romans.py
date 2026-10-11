#!/usr/bin/env python3
"""Generate every Roman numeral label with correct accidentals (b, #, bb, ##)
relative to the major scale. Store which scale/degree/quality each belongs to."""

import sqlite3
import json
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"

# (scale_type, display, family, intervals)
SCALES = [
    ("major",          "Major (Ionian)",      [0,2,4,5,7,9,11]),
    ("dorian",         "Dorian",              [0,2,3,5,7,9,10]),
    ("phrygian",       "Phrygian",            [0,1,3,5,7,8,10]),
    ("lydian",         "Lydian",              [0,2,4,6,7,9,11]),
    ("mixolydian",     "Mixolydian",          [0,2,4,5,7,9,10]),
    ("natural_minor",  "Natural Minor",       [0,2,3,5,7,8,10]),
    ("locrian",        "Locrian",             [0,1,3,5,6,8,10]),
    ("harmonic_minor", "Harmonic Minor",      [0,2,3,5,7,8,11]),
    ("melodic_minor",  "Melodic Minor (asc)", [0,2,3,5,7,9,11]),
]

ROMAN_BASE = ["I", "II", "III", "IV", "V", "VI", "VII"]
MAJOR_INTERVALS = [0, 2, 4, 5, 7, 9, 11]

def build_triad(intervals, degree_idx):
    """Stack scale degrees 1-3-5 from a given degree (index into scale)."""
    n = len(intervals)
    idxs = [(degree_idx + k) % n for k in (0, 2, 4)]
    pitches = []
    for j in idxs:
        p = intervals[j]
        while pitches and p <= pitches[-1]:
            p += 12
        pitches.append(p)
    return pitches

def classify(pitches):
    rel = tuple(pitches[i] - pitches[0] for i in range(len(pitches)))
    return {
        (0, 4, 7): "major",
        (0, 3, 7): "minor",
        (0, 3, 6): "diminished",
        (0, 4, 8): "augmented",
    }.get(rel, "other")

def accidental_prefix(degree_num, actual_root_interval):
    expected = MAJOR_INTERVALS[degree_num - 1]
    diff = actual_root_interval - expected
    while diff > 6:  diff -= 12
    while diff < -6: diff += 12
    return {0:"", 1:"#", 2:"##", -1:"b", -2:"bb"}.get(diff, f"({diff:+d})")

def roman_label(degree_num, root_interval, quality):
    acc = accidental_prefix(degree_num, root_interval)
    base = ROMAN_BASE[degree_num - 1]
    if quality in ("major", "augmented"):
        label = acc + base
    else:
        label = acc + base.lower()
    if quality == "diminished":
        label += "°"
    elif quality == "augmented":
        label += "+"
    return label

def main():
    conn = sqlite3.connect(DB)
    c = conn.cursor()

    c.execute("DROP TABLE IF EXISTS roman_numerals")
    c.execute("""
        CREATE TABLE roman_numerals (
            id               INTEGER PRIMARY KEY,
            label            TEXT NOT NULL,
            scale_type       TEXT NOT NULL,
            scale_display    TEXT NOT NULL,
            degree           INTEGER NOT NULL,
            quality          TEXT NOT NULL,
            root_interval    INTEGER NOT NULL,
            chord_intervals  TEXT NOT NULL,
            source           TEXT NOT NULL,
            UNIQUE(label, scale_type)
        )
    """)
    c.execute("CREATE INDEX idx_rn_label ON roman_numerals(label)")
    c.execute("CREATE INDEX idx_rn_scale ON roman_numerals(scale_type)")

    total = 0
    for scale_type, scale_display, intervals in SCALES:
        for d in range(len(intervals)):
            pitches = build_triad(intervals, d)
            quality = classify(pitches)
            root_interval = pitches[0]
            degree_num = d + 1
            label = roman_label(degree_num, root_interval, quality)
            c.execute("""
                INSERT OR REPLACE INTO roman_numerals
                (label, scale_type, scale_display, degree, quality,
                 root_interval, chord_intervals, source)
                VALUES (?, ?, ?, ?, ?, ?, ?, ?)
            """, (label, scale_type, scale_display, degree_num, quality,
                  root_interval, json.dumps(pitches), "generated"))
            total += 1

    conn.commit()
    print(f"Inserted {total} rows.\n")

    print("Distinct roman labels:")
    for r in c.execute("SELECT DISTINCT label FROM roman_numerals ORDER BY label"):
        print(f"  {r[0]}")

    print("\nRoman numerals in each scale:")
    for scale_type, scale_display, _ in SCALES:
        labels = [r[0] for r in c.execute(
            "SELECT label FROM roman_numerals WHERE scale_type=? ORDER BY degree",
            (scale_type,))]
        print(f"  {scale_display:22s}  {' '.join(labels)}")

    print("\n'V' and 'bV' resolved across scales:")
    for lbl in ("V", "bV", "v"):
        rows = list(c.execute("""
            SELECT scale_display, degree, quality, root_interval, chord_intervals
            FROM roman_numerals WHERE label=? ORDER BY scale_type
        """, (lbl,)))
        print(f"  {lbl}:")
        for r in rows:
            print(f"    {r[0]:22s} degree {r[1]}  {r[2]:12s}  "
                  f"root_interval {r[3]:>2}  chord {r[4]}")

    conn.close()

if __name__ == "__main__":
    main()