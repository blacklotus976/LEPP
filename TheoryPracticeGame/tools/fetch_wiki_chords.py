#!/usr/bin/env python3
"""Fetch Wikipedia summaries for chord/scale types. Rate-limited to
1 req/sec, skips entries already cached, retries on failure."""

import sqlite3, urllib.request, urllib.parse, json, time
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"

CHORD_ARTICLES = {
    "major": "Major chord", "minor": "Minor chord",
    "augmented": "Augmented triad", "diminished": "Diminished triad",
    "sus2": "Suspended chord", "sus4": "Suspended chord",
    "suspended_second": "Suspended chord",
    "suspended_fourth": "Suspended chord",
    "suspended_fourth_seventh": "Suspended chord",
    "suspended_fourth_flat_ninth": "Suspended chord",
    "sixth": "Sixth chord", "sixth_added_ninth": "Sixth chord",
    "minor_sixth": "Sixth chord",
    "major_seventh": "Major seventh chord",
    "minor_seventh": "Minor seventh chord",
    "dominant_seventh": "Dominant seventh chord",
    "minor_major_seventh": "Minor major seventh chord",
    "half_diminished": "Half-diminished seventh chord",
    "diminished_seventh": "Diminished seventh chord",
    "augmented_seventh": "Augmented seventh chord",
    "major_ninth": "Ninth chord", "minor_ninth": "Ninth chord",
    "dominant_ninth": "Ninth chord",
    "major_eleventh": "Eleventh chord",
    "minor_eleventh": "Eleventh chord",
    "eleventh": "Eleventh chord",
    "major_thirteenth": "Thirteenth", "minor_thirteenth": "Thirteenth",
    "dominant_thirteenth": "Thirteenth",
    "fifth": "Power chord", "altered": "Altered chord",
    "lydian_dominant_seventh": "Lydian chord",
    "major_seventh_flat_sixth": "Major seventh chord",
    "major_seventh_sharp_eleventh": "Lydian chord",
    "major_sharp_eleventh_lydian": "Lydian chord",
    "minor_augmented": "Augmented triad",
    "minor_major_ninth": "Ninth chord",
    "seventh_augmented_fifth": "Augmented seventh chord",
    "dominant_flat_ninth": "Ninth chord",
    "dominant_sharp_ninth": "Ninth chord",
}

SCALE_ARTICLES = {
    "major": "Major scale", "major pentatonic": "Pentatonic scale",
    "minor": "Minor scale", "minor pentatonic": "Pentatonic scale",
    "harmonic minor": "Minor scale", "melodic minor": "Minor scale",
    "dorian": "Dorian mode", "phrygian": "Phrygian mode",
    "lydian": "Lydian mode", "mixolydian": "Mixolydian mode",
    "locrian": "Locrian mode", "ionian": "Ionian mode",
    "aeolian": "Aeolian mode", "blues": "Blues scale",
    "major blues": "Blues scale", "minor blues": "Blues scale",
    "bebop": "Bebop scale", "whole tone": "Whole tone scale",
    "diminished": "Octatonic scale", "chromatic": "Chromatic scale",
}


def fetch_wiki(title, retries=3):
    url = "https://en.wikipedia.org/api/rest_v1/page/summary/" + urllib.parse.quote(title)
    req = urllib.request.Request(url, headers={
        "User-Agent": "TheoryPracticePlugin/1.0 (educational; contact james@example.com)"
    })
    for attempt in range(retries):
        try:
            with urllib.request.urlopen(req, timeout=20) as r:
                data = json.loads(r.read().decode())
            return data.get("extract", ""), data.get("content_urls", {}).get("desktop", {}).get("page", "")
        except urllib.error.HTTPError as e:
            if e.code == 429:
                wait = 3 * (attempt + 1)
                print(f"    429, waiting {wait}s...")
                time.sleep(wait)
                continue
            raise
        except Exception as e:
            print(f"    error: {e}")
            time.sleep(2)
    raise RuntimeError("giving up after retries")


def already_cached(c, subject_type, subject_key):
    row = c.execute("""
        SELECT 1 FROM annotations
        WHERE subject_type=? AND subject_key=? AND field='summary'
    """, (subject_type, subject_key)).fetchone()
    return row is not None


def main():
    conn = sqlite3.connect(DB)
    c = conn.cursor()

    print("Chord-type articles:")
    for key, title in CHORD_ARTICLES.items():
        if already_cached(c, "chord_type", key):
            print(f"  {key:35s} cached")
            continue
        try:
            text, url = fetch_wiki(title)
            c.execute("""
                INSERT OR REPLACE INTO annotations
                (subject_type, subject_key, field, text, source_url, source_name, fetched_at)
                VALUES ('chord_type', ?, 'summary', ?, ?, 'Wikipedia', datetime('now'))
            """, (key, text, url))
            conn.commit()
            print(f"  {key:35s} <- {title} ({len(text)} chars)")
            time.sleep(1.2)
        except Exception as e:
            print(f"  {key:35s} FAILED: {e}")

    print("\nScale-type articles:")
    for key, title in SCALE_ARTICLES.items():
        if already_cached(c, "scale_type", key):
            print(f"  {key:35s} cached")
            continue
        try:
            text, url = fetch_wiki(title)
            c.execute("""
                INSERT OR REPLACE INTO annotations
                (subject_type, subject_key, field, text, source_url, source_name, fetched_at)
                VALUES ('scale_type', ?, 'summary', ?, ?, 'Wikipedia', datetime('now'))
            """, (key, text, url))
            conn.commit()
            print(f"  {key:35s} <- {title} ({len(text)} chars)")
            time.sleep(1.2)
        except Exception as e:
            print(f"  {key:35s} FAILED: {e}")

    total = c.execute("SELECT COUNT(*) FROM annotations").fetchone()[0]
    by_type = dict(c.execute("SELECT subject_type, COUNT(*) FROM annotations GROUP BY subject_type").fetchall())
    print(f"\nAnnotations table: {total} rows")
    for k, v in by_type.items():
        print(f"  {k}: {v}")
    conn.close()


if __name__ == "__main__":
    main()