#!/usr/bin/env python3
"""Download sampleflip-midi (3,764 chord-progression MIDI files, 16 MB),
parse each one, tag notes as role='progression' (they're all progression),
populate songs + song_notes. One-time download, kept in tools/midi_cache/."""

import os, sqlite3, urllib.request, json, zipfile, io, time
from pathlib import Path
import mido

BASE = Path(__file__).resolve().parent.parent
DB = BASE / "theory_practice.db"
MIDI_DIR = BASE / "tools" / "midi_cache"
MIDI_DIR.mkdir(parents=True, exist_ok=True)

# sampleflip-midi on HuggingFace (public dataset)
# We download the smallest shard directly.
HF_BASE = "https://huggingface.co/datasets/sampleflip/midi/resolve/main"

# Try a few known shard files
CANDIDATES = [
    "midi_progressions.zip",
    "sampleflip-midi.zip",
    "progressions.zip",
]


def try_download():
    for name in CANDIDATES:
        url = f"{HF_BASE}/{name}"
        print(f"  trying {url}")
        try:
            req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0"})
            with urllib.request.urlopen(req, timeout=30) as r:
                data = r.read()
            print(f"  got {len(data)} bytes")
            return data
        except Exception as e:
            print(f"    {e}")
    return None


def main():
    print("Looking for sampleflip-midi dataset...")
    data = try_download()
    if not data:
        print("\nAutomatic download didn't work. We need the real URL.")
        print("Please run this in your browser, then paste the download link:")
        print("  https://huggingface.co/datasets/sampleflip/midi/tree/main")
        return

    # If we got a zip, extract all .mid files
    print("Extracting MIDI files...")
    z = zipfile.ZipFile(io.BytesIO(data))
    mid_files = [n for n in z.namelist() if n.lower().endswith(".mid")]
    print(f"  found {len(mid_files)} MIDI files")

    conn = sqlite3.connect(DB)
    c = conn.cursor()

    songs_added = 0
    notes_added = 0

    for i, name in enumerate(mid_files[:500]):  # cap at 500 for first run
        try:
            midi_bytes = z.read(name)
            mid = mido.MidiFile(file=io.BytesIO(midi_bytes))
        except Exception as e:
            continue

        # Extract notes with absolute time in beats
        tpb = mid.ticks_per_beat
        notes = []  # (pitch, start_beat, length_beats, channel)
        active = {}  # (pitch, channel) -> start_tick
        abs_tick = 0
        for track in mid.tracks:
            abs_tick = 0
            for msg in track:
                abs_tick += msg.time
                if msg.type == "note_on" and msg.velocity > 0:
                    active[(msg.note, msg.channel)] = abs_tick
                elif msg.type == "note_off" or (msg.type == "note_on" and msg.velocity == 0):
                    key = (msg.note, msg.channel)
                    if key in active:
                        start = active.pop(key)
                        notes.append((msg.note, start / tpb, (abs_tick - start) / tpb, msg.channel))

        if not notes:
            continue

        # Insert song row
        c.execute("""
            INSERT INTO songs (title, artist, progression_id, source)
            VALUES (?, '', NULL, 'sampleflip')
        """, (name.replace(".mid", ""),))
        song_id = c.lastrowid
        songs_added += 1

        # Insert each note with role='progression' (sampleflip has ONLY chords)
        for pitch, start, length, channel in notes:
            c.execute("""
                INSERT INTO song_notes (song_id, pitch, beat, length_beats, channel, role)
                VALUES (?, ?, ?, ?, ?, 'progression')
            """, (song_id, pitch, start, length, channel))
            notes_added += 1

        # Save the MIDI file to disk cache
        (MIDI_DIR / name).write_bytes(midi_bytes)

        if (i + 1) % 50 == 0:
            conn.commit()
            print(f"  {i+1} songs processed, {notes_added} notes")

    conn.commit()
    print(f"\nDone. Added {songs_added} songs, {notes_added} notes.")
    conn.close()


if __name__ == "__main__":
    main()