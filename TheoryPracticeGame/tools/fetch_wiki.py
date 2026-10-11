#!/usr/bin/env python3
"""Fetch Wikipedia summaries for named chord progressions and cache them
in the annotations table. Verbatim, with source URL."""

import sqlite3, urllib.request, urllib.parse, json
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"

# Wikipedia article titles for each progression we have
WIKI_MAP = {
    "I-V-vi-IV":         "I–V–vi–IV progression",
    "vi-IV-I-V":         "I–V–vi–IV progression",
    "I-vi-IV-V":         "50s progression",
    "I-IV-V-I":          "List of chord progressions",
    "ii-V-I":            "ii–V–I progression",
    "I-bVII-IV-I":       "Mixolydian mode",
    "i-bVII-bVI-V":      "Andalusian cadence",
    "i-bVI-bIII-bVII":   "List of chord progressions",
    "I-V-I":             "Cadence (music)",
    "IV-V-I":            "Cadence (music)",
    "Imaj7-vi7-ii7-V7":  "Rhythm changes",
    "ii7-V7-Imaj7":      "ii–V–I progression",
    "I-vi-ii-V":         "I Got Rhythm",
    "i-iv-V-i":          "Andalusian cadence",
}

def fetch_wiki(title):
    url = "https://en.wikipedia.org/api/rest_v1/page/summary/" + urllib.parse.quote(title)
    req = urllib.request.Request(url, headers={"User-Agent": "TheoryPracticePlugin/1.0"})
    with urllib.request.urlopen(req, timeout=20) as r:
        data = json.loads(r.read().decode())
    return data.get("extract", ""), data.get("content_urls", {}).get("desktop", {}).get("page", "")

conn = sqlite3.connect(DB)
c = conn.cursor()

for prog_id, wiki_title in WIKI_MAP.items():
    try:
        text, url = fetch_wiki(wiki_title)
        c.execute("""
            INSERT OR REPLACE INTO annotations
            (subject_type, subject_key, field, text, source_url, source_name, fetched_at)
            VALUES ('progression', ?, 'journey', ?, ?, 'Wikipedia', datetime('now'))
        """, (prog_id, text, url))
        print(f"  {prog_id:25s} <- {wiki_title} ({len(text)} chars)")
    except Exception as e:
        print(f"  {prog_id:25s} FAILED: {e}")

conn.commit()
n = c.execute("SELECT COUNT(*) FROM annotations").fetchone()[0]
print(f"\nAnnotations table now has {n} rows.")
conn.close()