#!/usr/bin/env python3
"""Build the progressions table. Each progression is a sequence of Roman
numerals. When the user picks a progression + scale, the plugin resolves
each Roman against roman_numerals in that scale's context."""

import sqlite3
import json
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"

# (id, category, [romans], short_description)
# description is metadata, not verbatim text — verbatim text comes later from
# annotations. This is just a UI grouping label.
PROGRESSIONS = [
    # ── CLASSICAL / CADENCE ────────────────────────────────────────
    ("I-IV-V-I",         "Classical", ["I","IV","V","I"],
     "The classic cadence. Tonic, subdominant, dominant, tonic."),
    ("I-V-I",            "Classical", ["I","V","I"],
     "Simplest authentic cadence."),
    ("ii-V-I",           "Classical", ["ii","V","I"],
     "The strongest cadence — used everywhere in tonal music."),
    ("IV-V-I",           "Classical", ["IV","V","I"],
     "Plagal-to-authentic motion."),
    ("I-vi-ii-V",        "Classical", ["I","vi","ii","V"],
     "Circle-of-fifths descent."),
    ("iii-vi-ii-V",      "Classical", ["iii","vi","ii","V"],
     "Circle-of-fifths, starting on iii."),
    ("vi-ii-V-I",        "Classical", ["vi","ii","V","I"],
     "Circle-of-fifths, resolving to I."),

    # ── POP ────────────────────────────────────────────────────────
    ("I-V-vi-IV",        "Pop", ["I","V","vi","IV"],
     "The axis progression. Most common pop progression in the last 30 years."),
    ("vi-IV-I-V",        "Pop", ["vi","IV","I","V"],
     "The axis progression starting on vi."),
    ("I-vi-IV-V",        "Pop", ["I","vi","IV","V"],
     "The '50s progression / doo-wop changes."),
    ("I-IV-vi-V",        "Pop", ["I","IV","vi","V"],
     "Axis variant with a different emotional shape."),
    ("IV-I-V-vi",        "Pop", ["IV","I","V","vi"],
     "Axis variant starting on IV."),
    ("vi-I-V-IV",        "Pop", ["vi","I","V","IV"],
     "Minor-start axis variant."),
    ("I-iii-IV-V",       "Pop", ["I","iii","IV","V"],
     "Gentle pop cadence with the iii as passing chord."),
    ("I-vi-iii-V",       "Pop", ["I","vi","iii","V"],
     "Descending pop progression."),

    # ── ROCK / MIXOLYDIAN ──────────────────────────────────────────
    ("I-bVII-IV-I",      "Rock", ["I","bVII","IV","I"],
     "Mixolydian rock vamp (e.g., Sweet Home Alabama)."),
    ("I-bVII-IV",        "Rock", ["I","bVII","IV"],
     "Three-chord rock vamp."),
    ("I-IV-bVII-IV",     "Rock", ["I","IV","bVII","IV"],
     "Rock progression using the bVII."),
    ("I-bIII-bVII-IV",   "Rock", ["I","bIII","bVII","IV"],
     "Modal rock progression."),
    ("I-V-bVII-IV",      "Rock", ["I","V","bVII","IV"],
     "Rock with mixed V and bVII."),

    # ── MINOR ──────────────────────────────────────────────────────
    ("i-bVII-bVI-V",     "Minor", ["i","bVII","bVI","V"],
     "Andalusian cadence — descended from Phrygian."),
    ("i-bVI-bIII-bVII",  "Minor", ["i","bVI","bIII","bVII"],
     "Minor pop progression."),
    ("i-bVII-bVI-bVII",  "Minor", ["i","bVII","bVI","bVII"],
     "Minor vamp."),
    ("i-iv-v-i",         "Minor", ["i","iv","v","i"],
     "Natural minor cadence."),
    ("i-iv-V-i",         "Minor", ["i","iv","V","i"],
     "Harmonic minor cadence — with a raised 7 in V."),
    ("i-ii°-V-i",        "Minor", ["i","ii°","V","i"],
     "Harmonic minor full cadence."),
    ("i-VI-III-VII",     "Minor", ["i","VI","III","VII"],
     "Minor pop 'epic' progression."),
    ("i-bIII-bVII-iv",   "Minor", ["i","bIII","bVII","iv"],
     "Minor modal loop."),
    ("i-v-bVI-bIII",     "Minor", ["i","v","bVI","bIII"],
     "Descending minor progression."),

    # ── JAZZ ───────────────────────────────────────────────────────
    ("Imaj7-vi7-ii7-V7", "Jazz", ["Imaj7","vi7","ii7","V7"],
     "Rhythm-changes A section turnaround."),
    ("ii7-V7-Imaj7",     "Jazz", ["ii7","V7","Imaj7"],
     "The jazz cadence with 7ths."),
    ("iii7-vi7-ii7-V7",  "Jazz", ["iii7","vi7","ii7","V7"],
     "Extended turnaround."),
    ("ii7-V7-i",         "Jazz", ["ii7","V7","i"],
     "Minor jazz cadence."),
    ("I-vi-ii-V",        "Jazz", ["I","vi","ii","V"],
     "The 'I Got Rhythm' turnaround."),

    # ── MODAL ──────────────────────────────────────────────────────
    ("i-bVII-IV",        "Modal", ["i","bVII","IV"],
     "Dorian vamp."),
    ("I-II",             "Modal", ["I","II"],
     "Lydian vamp."),
    ("i-bII",            "Modal", ["i","bII"],
     "Phrygian vamp."),
]

def main():
    conn = sqlite3.connect(DB)
    c = conn.cursor()

    c.execute("DROP TABLE IF EXISTS progressions")
    c.execute("""
        CREATE TABLE progressions (
            id            TEXT PRIMARY KEY,
            romans        TEXT NOT NULL,
            category      TEXT NOT NULL,
            short_note    TEXT,
            source        TEXT NOT NULL
        )
    """)
    c.execute("CREATE INDEX idx_prog_cat ON progressions(category)")

    for pid, category, romans, note in PROGRESSIONS:
        c.execute("""
            INSERT OR REPLACE INTO progressions
            (id, romans, category, short_note, source)
            VALUES (?, ?, ?, ?, ?)
        """, (pid, json.dumps(romans), category, note, "standard"))

    conn.commit()
    total = c.execute("SELECT COUNT(*) FROM progressions").fetchone()[0]
    print(f"Inserted {total} progressions.\n")

    print("By category:")
    for r in c.execute("SELECT category, COUNT(*) FROM progressions GROUP BY category ORDER BY category"):
        print(f"  {r[0]:12s}  {r[1]}")

    print("\nAll progressions:")
    for r in c.execute("SELECT id, category, romans FROM progressions ORDER BY category, id"):
        romans = json.loads(r[2])
        print(f"  [{r[1]:10s}]  {r[0]:22s}  {' '.join(romans)}")

    # ── resolution test: how does I-V-vi-IV look in C major vs A minor? ──
    print("\nResolution test — I-V-vi-IV:")
    for scale_type in ("major", "natural_minor", "dorian"):
        print(f"  scale = {scale_type}:")
        for roman in ["I","V","vi","IV"]:
            row = c.execute("""
                SELECT quality, root_interval, chord_intervals
                FROM roman_numerals
                WHERE scale_type=? AND label=?
            """, (scale_type, roman)).fetchone()
            if row:
                print(f"    {roman:4s}  ->  {row[0]:12s}  root +{row[1]} semitones  chord {row[2]}")
            else:
                print(f"    {roman:4s}  ->  (not present in this scale)")

    conn.close()

if __name__ == "__main__":
    main()