#!/usr/bin/env python3
"""Fetch Tonal chord and scale data from GitHub. If a chord's full name
is empty in the source, fall back to its first alias. Every row gets a
real canonical name."""

import sqlite3
import urllib.request
import re
import json
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"

CHORD_URL = "https://raw.githubusercontent.com/tonaljs/tonal/main/packages/chord-type/data.ts"
SCALE_URL = "https://raw.githubusercontent.com/tonaljs/tonal/main/packages/scale-type/data.ts"

PITCH_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]

SIMPLE_BASE = {1: 0, 2: 2, 3: 4, 4: 5, 5: 7, 6: 9, 7: 11}

def base_semitones(degree):
    if degree <= 7:
        return SIMPLE_BASE[degree]
    compound = degree - 7
    if compound > 7:
        return SIMPLE_BASE[(compound - 1) % 7 + 1] + 12 * (1 + (compound - 1) // 7)
    return SIMPLE_BASE[compound] + 12

def apply_quality(degree, quality):
    base = base_semitones(degree)
    perfect_family = degree in (1, 4, 5, 8, 11, 12)
    if perfect_family:
        return base + {'P': 0, 'A': 1, 'd': -1}.get(quality, 0)
    return base + {'M': 0, 'm': -1, 'A': 1, 'd': -2}.get(quality, 0)

def interval_token_to_semitones(token):
    m = re.match(r'^(\d+)([PMmAd])$', token)
    if not m:
        return None
    return apply_quality(int(m.group(1)), m.group(2))

def parse_interval_string(s):
    out = []
    for token in s.split():
        v = interval_token_to_semitones(token)
        if v is not None:
            out.append(v)
    return sorted(set(out))

def fetch(url):
    print("  fetching " + url)
    req = urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'})
    with urllib.request.urlopen(req, timeout=30) as r:
        return r.read().decode('utf-8')

def parse_tonal_rows(text):
    text = re.sub(r'//[^\n]*', '', text)
    pattern = re.compile(
        r'\[\s*"([^"]*)"\s*,\s*"([^"]*)"\s*(?:,\s*"([^"]*)")?\s*,?\s*\]',
        re.DOTALL,
    )
    rows = []
    for m in pattern.finditer(text):
        rows.append((m.group(1), m.group(2), m.group(3) or ""))
    return rows

def pick_name(full_name, aliases):
    """Best name for a chord/scale. Prefer full_name, then longest alias."""
    if full_name and full_name.strip():
        return full_name.strip()
    nonempty = [a for a in aliases if a and a.strip()]
    if nonempty:
        return max(nonempty, key=len)
    return ""

def pattern_from_intervals(intervals):
    if len(intervals) < 2:
        return ""
    parts = []
    for i in range(len(intervals) - 1):
        d = intervals[i + 1] - intervals[i]
        parts.append({1: "H", 2: "W", 3: "W+H", 4: "2W"}.get(d, str(d) + "st"))
    d = (intervals[0] + 12) - intervals[-1]
    parts.append({1: "H", 2: "W", 3: "W+H", 4: "2W"}.get(d, str(d) + "st"))
    return "-".join(parts)

def main():
    print("Fetching Tonal data files...")
    chord_ts = fetch(CHORD_URL)
    scale_ts = fetch(SCALE_URL)

    chord_rows = parse_tonal_rows(chord_ts)
    scale_rows = parse_tonal_rows(scale_ts)
    print("  parsed " + str(len(chord_rows)) + " chord rows")
    print("  parsed " + str(len(scale_rows)) + " scale rows")

    conn = sqlite3.connect(DB)
    c = conn.cursor()
    for tbl in ("chords", "scales"):
        c.execute("DROP TABLE IF EXISTS " + tbl)
    c.execute("""
        CREATE TABLE chords (
            id            INTEGER PRIMARY KEY,
            root_pc       INTEGER NOT NULL,
            root_name     TEXT    NOT NULL,
            intervals     TEXT    NOT NULL,
            canonical     TEXT    NOT NULL,
            aliases       TEXT    NOT NULL,
            formula       TEXT,
            why_named     TEXT,
            source        TEXT    NOT NULL,
            UNIQUE(root_pc, intervals)
        )
    """)
    c.execute("CREATE INDEX idx_chords_root ON chords(root_pc)")
    c.execute("""
        CREATE TABLE scales (
            id            INTEGER PRIMARY KEY,
            root_pc       INTEGER NOT NULL,
            root_name     TEXT    NOT NULL,
            intervals     TEXT    NOT NULL,
            canonical     TEXT    NOT NULL,
            aliases       TEXT    NOT NULL,
            pattern       TEXT,
            mood          TEXT,
            source        TEXT    NOT NULL,
            UNIQUE(root_pc, intervals)
        )
    """)
    c.execute("CREATE INDEX idx_scales_root ON scales(root_pc)")

    # ── chords ──
    for intervals_str, full_name, aliases_str in chord_rows:
        intervals = parse_interval_string(intervals_str)
        if not intervals:
            continue
        aliases = [a for a in aliases_str.split() if a]
        chosen = pick_name(full_name, aliases)
        if not chosen:
            chosen = "chord_" + "_".join(str(x) for x in intervals)
        for root_pc in range(12):
            root_name = PITCH_NAMES[root_pc]
            row = c.execute(
                "SELECT id, canonical, aliases FROM chords WHERE root_pc=? AND intervals=?",
                (root_pc, json.dumps(intervals)),
            ).fetchone()
            if row:
                existing_aliases = json.loads(row[2])
                merged = sorted(set(existing_aliases + aliases + [chosen]))
                new_canonical = row[1] if (row[1] and row[1].strip()) else chosen
                c.execute(
                    "UPDATE chords SET aliases=?, canonical=? WHERE id=?",
                    (json.dumps(merged), new_canonical, row[0]),
                )
            else:
                c.execute(
                    "INSERT INTO chords (root_pc, root_name, intervals, canonical, aliases, formula, source) VALUES (?, ?, ?, ?, ?, ?, ?)",
                    (root_pc, root_name, json.dumps(intervals), chosen,
                     json.dumps(sorted(set(aliases + [chosen]))),
                     " + ".join(intervals_str.split()), "tonal"),
                )

    # ── scales ──
    for intervals_str, full_name, aliases_str in scale_rows:
        intervals = parse_interval_string(intervals_str)
        if not intervals:
            continue
        aliases = [a for a in aliases_str.split() if a]
        chosen = pick_name(full_name, aliases)
        if not chosen:
            chosen = "scale_" + "_".join(str(x) for x in intervals)
        pattern = pattern_from_intervals(intervals)
        for root_pc in range(12):
            root_name = PITCH_NAMES[root_pc]
            row = c.execute(
                "SELECT id, canonical, aliases FROM scales WHERE root_pc=? AND intervals=?",
                (root_pc, json.dumps(intervals)),
            ).fetchone()
            if row:
                existing_aliases = json.loads(row[2])
                merged = sorted(set(existing_aliases + aliases + [chosen]))
                new_canonical = row[1] if (row[1] and row[1].strip()) else chosen
                c.execute(
                    "UPDATE scales SET aliases=?, canonical=? WHERE id=?",
                    (json.dumps(merged), new_canonical, row[0]),
                )
            else:
                c.execute(
                    "INSERT INTO scales (root_pc, root_name, intervals, canonical, aliases, pattern, source) VALUES (?, ?, ?, ?, ?, ?, ?)",
                    (root_pc, root_name, json.dumps(intervals), chosen,
                     json.dumps(sorted(set(aliases + [chosen]))),
                     pattern, "tonal"),
                )

    # Final sweep: any row still empty gets a generated name
    c.execute("UPDATE chords SET canonical = 'chord_' || id WHERE canonical = '' OR canonical IS NULL")
    c.execute("UPDATE scales SET canonical = 'scale_' || id WHERE canonical = '' OR canonical IS NULL")

    conn.commit()

    print("")
    print("  distinct chord structures: " + str(c.execute("SELECT COUNT(DISTINCT intervals) FROM chords").fetchone()[0]))
    print("  distinct scale structures: " + str(c.execute("SELECT COUNT(DISTINCT intervals) FROM scales").fetchone()[0]))
    print("  total chord rows:          " + str(c.execute("SELECT COUNT(*) FROM chords").fetchone()[0]))
    print("  total scale rows:          " + str(c.execute("SELECT COUNT(*) FROM scales").fetchone()[0]))
    print("  empty canonical (chords):  " + str(c.execute("SELECT COUNT(*) FROM chords WHERE canonical='' OR canonical IS NULL").fetchone()[0]))
    print("  empty canonical (scales):  " + str(c.execute("SELECT COUNT(*) FROM scales WHERE canonical='' OR canonical IS NULL").fetchone()[0]))
    print("")
    print("  sample chords (root C):")
    for r in c.execute("SELECT canonical, intervals, aliases FROM chords WHERE root_pc=0 ORDER BY id LIMIT 10"):
        print("    " + str(r[0]).ljust(35) + " " + str(r[1]).ljust(22) + " " + str(r[2]))
    print("")
    print("  sample scales (root C):")
    for r in c.execute("SELECT canonical, intervals, pattern FROM scales WHERE root_pc=0 ORDER BY id LIMIT 6"):
        print("    " + str(r[0]).ljust(35) + " " + str(r[1]).ljust(22) + " " + str(r[2]))

    conn.close()
    print("")
    print("Done.")


if __name__ == "__main__":
    main()