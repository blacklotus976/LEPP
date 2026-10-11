#!/usr/bin/env python3
"""Parse songs.title into key + progression_romans + emotion_tags.
Filenames look like: "Bb - I I IM-5 IM-5 IV IV V Vsus2 - Joyful Triumpha".
Adds columns to songs; preserves title as the original string."""

import sqlite3, json, re
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"

def parse_title(t):
    """Returns (key, [romans], [emotions]) or (None, [], []) if unparseable."""
    if not t:
        return None, [], []
    parts = [p.strip() for p in t.split(" - ")]
    if len(parts) < 2:
        return None, [], []
    key = parts[0]
    # Last part is emotions (if there are 3 parts), middle parts are progression
    if len(parts) >= 3:
        progression_part = " - ".join(parts[1:-1])
        emotion_part = parts[-1]
    else:
        progression_part = parts[1]
        emotion_part = ""
    # Split progression into roman tokens by whitespace
    romans = [r.strip() for r in progression_part.split() if r.strip()]
    # Split emotions by whitespace (they may be "Joyful Triumphant")
    emotions = [e.strip() for e in emotion_part.split() if e.strip()]
    return key, romans, emotions


def main():
    conn = sqlite3.connect(DB)
    c = conn.cursor()

    # Add columns if missing
    existing = [r[1] for r in c.execute("PRAGMA table_info(songs)")]
    for col in ("key", "progression_romans", "emotion_tags"):
        if col not in existing:
            c.execute("ALTER TABLE songs ADD COLUMN " + col + " TEXT")
            print("Added column: " + col)

    print("")
    print("Parsing titles...")
    rows = list(c.execute("SELECT id, title FROM songs"))
    parsed = 0
    failed = 0
    for sid, title in rows:
        key, romans, emotions = parse_title(title)
        if key and romans:
            c.execute("""
                UPDATE songs
                SET key=?, progression_romans=?, emotion_tags=?
                WHERE id=?
            """, (key, json.dumps(romans), json.dumps(emotions), sid))
            parsed += 1
        else:
            failed += 1

    conn.commit()
    print("  parsed:  " + str(parsed))
    print("  failed:  " + str(failed))
    print("")

    print("Sample parsed rows:")
    for r in c.execute("""
        SELECT id, key, progression_romans, emotion_tags, genre
        FROM songs WHERE key IS NOT NULL LIMIT 10
    """):
        print("  " + str(r[0]).ljust(6) +
              str(r[1]).ljust(4) + "  " +
              str(r[2])[:50].ljust(52) +
              str(r[3])[:35].ljust(37) +
              "[" + str(r[4]) + "]")

    print("")
    print("Distinct keys:")
    for r in c.execute("SELECT DISTINCT key FROM songs WHERE key IS NOT NULL ORDER BY key"):
        print("  " + str(r[0]))

    print("")
    print("Top emotion tags (split from filenames):")
    from collections import Counter
    counter = Counter()
    for r in c.execute("SELECT emotion_tags FROM songs WHERE emotion_tags IS NOT NULL"):
        try:
            for e in json.loads(r[0]):
                counter[e] += 1
        except Exception:
            pass
    for tag, n in counter.most_common(30):
        print("  " + tag.ljust(25) + str(n))

    print("")
    print("Distinct progressions (first 20 unique):")
    seen = set()
    for r in c.execute("SELECT progression_romans FROM songs WHERE progression_romans IS NOT NULL"):
        try:
            romans = tuple(json.loads(r[0]))
            if romans not in seen:
                seen.add(romans)
                if len(seen) <= 20:
                    print("  " + " ".join(romans))
        except Exception:
            pass
    print("  ... total unique progressions: " + str(len(seen)))

    conn.close()
    print("")
    print("Done.")


if __name__ == "__main__":
    main()