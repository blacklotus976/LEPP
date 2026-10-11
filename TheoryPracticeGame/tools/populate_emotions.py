#!/usr/bin/env python3
"""Populate progression_emotions from the free-midi-chords songs.
For each unique progression (roman sequence), aggregate the emotion tags
of all songs that use it and store them with a count. Also link each song
to our progressions table where the roman sequence matches."""

import sqlite3, json, re
from collections import defaultdict, Counter
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"

def normalize_token(tok):
    """Strip chord-quality suffixes like 'sus4','7','add9','M-5' to a base
    Roman numeral + accidental. 'IM-5' -> 'I', 'Vsus2' -> 'V', 'vi7' -> 'vi',
    'Vadd9' -> 'V', 'I7' -> 'I', 'visus4' -> 'vi'."""
    m = re.match(r'^(b*#*)([iIvV]+)', tok)
    if not m:
        return tok
    return m.group(1) + m.group(2)


def main():
    conn = sqlite3.connect(DB)
    c = conn.cursor()

    # Clear any prior run
    c.execute("DELETE FROM progression_emotions WHERE source='free-midi-chords'")

    # Load all songs with parsed progression + emotions
    rows = list(c.execute("""
        SELECT id, key, progression_romans, emotion_tags
        FROM songs
        WHERE progression_romans IS NOT NULL
    """))
    print("Processing " + str(len(rows)) + " songs...")

    # For each song: normalize romans, join with '-', aggregate emotions
    prog_emotions = defaultdict(Counter)       # progression_id -> Counter(emotion)
    song_to_prog = {}                          # song_id -> progression_id

    for sid, key, romans_json, emo_json in rows:
        try:
            romans = json.loads(romans_json)
            emotions = json.loads(emo_json) if emo_json else []
        except Exception:
            continue
        normals = [normalize_token(r) for r in romans if r]
        if not normals:
            continue
        prog_id = "-".join(normals)
        song_to_prog[sid] = prog_id
        for e in emotions:
            if e and e.lower() != "cadence":
                prog_emotions[prog_id][e] += 1

    print("  unique normalized progressions: " + str(len(prog_emotions)))

    # Insert into progression_emotions
    inserted = 0
    for prog_id, counter in prog_emotions.items():
        total = sum(counter.values())
        for emotion, count in counter.most_common():
            score = count / total
            c.execute("""
                INSERT INTO progression_emotions
                (progression_id, emotion, score, source)
                VALUES (?, ?, ?, 'free-midi-chords')
            """, (prog_id, emotion, score))
            inserted += 1

    # Link songs to our progressions table where the ID matches exactly
    linked = 0
    for sid, prog_id in song_to_prog.items():
        exists = c.execute("SELECT 1 FROM progressions WHERE id=?", (prog_id,)).fetchone()
        if exists:
            c.execute("UPDATE songs SET progression_id=? WHERE id=?", (prog_id, sid))
            linked += 1

    conn.commit()
    print("  progression_emotions rows inserted: " + str(inserted))
    print("  songs linked to progressions table: " + str(linked))

    print("")
    print("Sample — emotions per progression (top 15 by emotion count):")
    for r in c.execute("""
        SELECT progression_id, COUNT(DISTINCT emotion) as n
        FROM progression_emotions
        GROUP BY progression_id
        ORDER BY n DESC LIMIT 15
    """):
        prog = r[0]
        tags = [x[0] for x in c.execute("""
            SELECT emotion FROM progression_emotions
            WHERE progression_id=? ORDER BY score DESC
        """, (prog,))]
        print("  " + prog.ljust(35) + " -> " + ", ".join(tags))

    print("")
    print("The emotion tags available:")
    for r in c.execute("SELECT DISTINCT emotion FROM progression_emotions ORDER BY emotion"):
        print("  " + r[0])

    print("")
    print("Sample lookup — songs that use I-V-vi-IV:")
    for r in c.execute("""
        SELECT s.title, s.key, s.emotion_tags
        FROM songs s
        WHERE s.progression_id='I-V-vi-IV'
        LIMIT 8
    """):
        print("  " + str(r[0])[:60] + "  [" + str(r[1]) + "]  " + str(r[2]))

    conn.close()
    print("")
    print("Done.")


if __name__ == "__main__":
    main()