#!/usr/bin/env python3
"""Download ldrolez/free-midi-chords progressions pack (4.5 MB, MIT license).
Contains 190 chord progressions per key, organized Major/Minor/Modal,
with mood-based tags. Parses each MIDI, tags all notes role='progression',
populates songs and song_notes."""

import os, sqlite3, urllib.request, json, zipfile, io, time
from pathlib import Path
import mido

BASE = Path(__file__).resolve().parent.parent
DB = BASE / "theory_practice.db"
MIDI_DIR = BASE / "tools" / "midi_cache"
MIDI_DIR.mkdir(parents=True, exist_ok=True)

DOWNLOAD_URL = (
    "https://github.com/ldrolez/free-midi-chords/releases/download/"
    "v0.20260314/free-midi-progressions-20260314.zip"
)


def download():
    print("Downloading free-midi-progressions (4.5 MB)...")
    req = urllib.request.Request(DOWNLOAD_URL, headers={"User-Agent": "Mozilla/5.0"})
    with urllib.request.urlopen(req, timeout=120) as r:
        data = r.read()
    print("  got " + str(len(data)) + " bytes")
    return data


def midi_notes(midi_bytes):
    """Extract (pitch, start_beat, length_beats, channel) from MIDI bytes."""
    try:
        mid = mido.MidiFile(file=io.BytesIO(midi_bytes))
    except Exception:
        return []
    tpb = mid.ticks_per_beat
    notes = []
    for track in mid.tracks:
        active = {}
        abs_tick = 0
        for msg in track:
            abs_tick += msg.time
            if msg.type == "note_on" and msg.velocity > 0:
                active[(msg.note, msg.channel)] = abs_tick
            elif msg.type == "note_off" or (msg.type == "note_on" and msg.velocity == 0):
                key = (msg.note, msg.channel)
                if key in active:
                    start = active.pop(key)
                    notes.append((msg.note, start / tpb,
                                  (abs_tick - start) / tpb, msg.channel))
    return notes


def main():
    data = download()
    print("Extracting...")
    z = zipfile.ZipFile(io.BytesIO(data))
    mid_files = [n for n in z.namelist() if n.lower().endswith(".mid")]
    print("  found " + str(len(mid_files)) + " MIDI files")

    conn = sqlite3.connect(DB)
    c = conn.cursor()

    # Clear previous song data (idempotent re-run)
    c.execute("DELETE FROM song_notes")
    c.execute("DELETE FROM songs")

    songs_added = 0
    notes_added = 0
    skipped = 0

    for i, name in enumerate(mid_files):
        try:
            midi_bytes = z.read(name)
        except Exception:
            skipped += 1
            continue

        notes = midi_notes(midi_bytes)
        if not notes:
            skipped += 1
            continue

        # Parse category from path: e.g. "Major/A/Progression_Name.mid"
        parts = name.split("/")
        category = parts[0] if len(parts) > 1 else "Unknown"
        title = parts[-1].replace(".mid", "")

        c.execute("""
            INSERT INTO songs (title, artist, progression_id, genre, source)
            VALUES (?, '', NULL, ?, 'free-midi-chords')
        """, (title, category))
        song_id = c.lastrowid
        songs_added += 1

        # All notes are progression notes (this pack contains only progressions)
        for pitch, start, length, channel in notes:
            c.execute("""
                INSERT INTO song_notes
                (song_id, pitch, beat, length_beats, channel, role)
                VALUES (?, ?, ?, ?, ?, 'progression')
            """, (song_id, pitch, start, length, channel))
            notes_added += 1

        # Save MIDI to disk cache
        safe_name = name.replace("/", "__")
        (MIDI_DIR / safe_name).write_bytes(midi_bytes)

        if (i + 1) % 100 == 0:
            conn.commit()
            print("  " + str(i + 1) + "/" + str(len(mid_files)) +
                  " processed, " + str(notes_added) + " notes")

    conn.commit()

    print("")
    print("Done.")
    print("  songs added:  " + str(songs_added))
    print("  notes added:  " + str(notes_added))
    print("  skipped:      " + str(skipped))
    print("  MIDI cache:   " + str(MIDI_DIR))

    # Show a sample
    print("")
    print("Sample songs:")
    for r in c.execute("SELECT id, title, genre FROM songs LIMIT 10"):
        print("  " + str(r[0]).ljust(6) + " " + str(r[1])[:50].ljust(52) +
              " [" + str(r[2]) + "]")

    print("")
    print("By category:")
    for r in c.execute("SELECT genre, COUNT(*) FROM songs GROUP BY genre ORDER BY COUNT(*) DESC"):
        print("  " + str(r[0]).ljust(30) + " " + str(r[1]))

    conn.close()


if __name__ == "__main__":
    main()