#!/usr/bin/env python3
"""Show what's actually in each table. One sample row per table, plus
the full populated fields of a random progression, chord, and scale."""

import sqlite3
import json
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"
conn = sqlite3.connect(DB)
conn.row_factory = sqlite3.Row
c = conn.cursor()

def hr(title):
    print("\n" + "=" * 70)
    print(title)
    print("=" * 70)

# ── 1. A random chord, showing every field ─────────────────────────
hr("CHORD — random row")
row = c.execute("SELECT * FROM chords ORDER BY RANDOM() LIMIT 1").fetchone()
for k in row.keys():
    print(f"  {k:15s} = {row[k]}")

# ── 2. A random scale ─────────────────────────────────────────────
hr("SCALE — random row")
row = c.execute("SELECT * FROM scales ORDER BY RANDOM() LIMIT 1").fetchone()
for k in row.keys():
    print(f"  {k:15s} = {row[k]}")

# ── 3. A random Roman numeral ─────────────────────────────────────
hr("ROMAN NUMERAL — random row")
row = c.execute("SELECT * FROM roman_numerals ORDER BY RANDOM() LIMIT 1").fetchone()
for k in row.keys():
    print(f"  {k:15s} = {row[k]}")

# ── 4. A random progression ───────────────────────────────────────
hr("PROGRESSION — random row")
row = c.execute("SELECT * FROM progressions ORDER BY RANDOM() LIMIT 1").fetchone()
for k in row.keys():
    print(f"  {k:15s} = {row[k]}")

# ── 5. Resolve that progression in a random scale ─────────────────
hr("RESOLUTION — random progression in random major key + mode")
prog = c.execute("SELECT * FROM progressions WHERE category='Pop' ORDER BY RANDOM() LIMIT 1").fetchone()
romans = json.loads(prog["romans"])
print(f"  progression: {prog['id']}")
print(f"  category:    {prog['category']}")
print(f"  short_note:  {prog['short_note']}")
print()
for scale_root_pc in [0, 7]:  # C and G
    scale_root_name = ["C","C#","D","D#","E","F","F#","G","G#","A","A#","B"][scale_root_pc]
    print(f"  In {scale_root_name} major:")
    for roman in romans:
        r = c.execute("""
            SELECT quality, root_interval, chord_intervals
            FROM roman_numerals
            WHERE scale_type='major' AND label=?
        """, (roman,)).fetchone()
        if r:
            chord_root_pc = (scale_root_pc + r["root_interval"]) % 12
            chord_root_name = ["C","C#","D","D#","E","F","F#","G","G#","A","A#","B"][chord_root_pc]
            intervals = json.loads(r["chord_intervals"])
            # produce note names
            note_names = []
            for iv in intervals:
                pc = (chord_root_pc + iv) % 12
                note_names.append(["C","C#","D","D#","E","F","F#","G","G#","A","A#","B"][pc])
            print(f"    {roman:5s} -> {chord_root_name:3s} {r['quality']:10s} notes: {' '.join(note_names)}")
        else:
            print(f"    {roman:5s} -> (not in major)")
    print()

# ── 6. What's empty ───────────────────────────────────────────────
hr("EMPTY TABLES (populated later)")
for tbl in ("progression_emotions", "songs", "song_notes", "annotations"):
    n = c.execute(f"SELECT COUNT(*) FROM {tbl}").fetchone()[0]
    print(f"  {tbl:22s} : {n} rows")

# ── 7. What text fields are empty right now ───────────────────────
hr("TEXT FIELDS STATUS")
chord_with_why = c.execute("SELECT COUNT(*) FROM chords WHERE why_named IS NOT NULL AND why_named != ''").fetchone()[0]
chord_total = c.execute("SELECT COUNT(*) FROM chords").fetchone()[0]
scale_with_mood = c.execute("SELECT COUNT(*) FROM scales WHERE mood IS NOT NULL AND mood != ''").fetchone()[0]
scale_total = c.execute("SELECT COUNT(*) FROM scales").fetchone()[0]
prog_with_desc = c.execute("SELECT COUNT(*) FROM progressions WHERE short_note IS NOT NULL AND short_note != ''").fetchone()[0]
prog_total = c.execute("SELECT COUNT(*) FROM progressions").fetchone()[0]
print(f"  chords.why_named          : {chord_with_why}/{chord_total} populated")
print(f"  scales.mood               : {scale_with_mood}/{scale_total} populated")
print(f"  progressions.short_note   : {prog_with_desc}/{prog_total} populated")

conn.close()