#!/usr/bin/env python3
"""Build theory_practice.db with the full schema. Idempotent: drops and
recreates on every run. Population scripts fill it in later steps."""

import sqlite3
from pathlib import Path

DB = Path(__file__).resolve().parent.parent / "theory_practice.db"

SCHEMA = """
PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;

-- TIER 1: THEORY PRIMITIVES

CREATE TABLE chords (
    id            INTEGER PRIMARY KEY,
    root_pc       INTEGER NOT NULL,
    root_name     TEXT    NOT NULL,
    chord_type    TEXT    NOT NULL,
    display_name  TEXT    NOT NULL,
    intervals     TEXT    NOT NULL,
    formula       TEXT,
    why_named     TEXT,
    source        TEXT    NOT NULL,
    UNIQUE(root_pc, chord_type)
);
CREATE INDEX idx_chords_root ON chords(root_pc);

CREATE TABLE scales (
    id            INTEGER PRIMARY KEY,
    root_pc       INTEGER NOT NULL,
    root_name     TEXT    NOT NULL,
    scale_type    TEXT    NOT NULL,
    mode_of       TEXT,
    display_name  TEXT    NOT NULL,
    intervals     TEXT    NOT NULL,
    pattern       TEXT,
    mood          TEXT,
    source        TEXT    NOT NULL,
    UNIQUE(root_pc, scale_type)
);
CREATE INDEX idx_scales_root ON scales(root_pc);

CREATE TABLE roman_numerals (
    id            INTEGER PRIMARY KEY,
    label         TEXT    NOT NULL UNIQUE,
    quality       TEXT,
    scale_degree  INTEGER,
    accidental    INTEGER DEFAULT 0,
    source        TEXT    NOT NULL
);

-- TIER 2: PROGRESSIONS & EMOTIONS

CREATE TABLE progressions (
    id            TEXT PRIMARY KEY,
    romans        TEXT NOT NULL,
    source        TEXT NOT NULL
);

CREATE TABLE progression_emotions (
    id              INTEGER PRIMARY KEY,
    progression_id  TEXT NOT NULL,
    emotion         TEXT NOT NULL,
    score           REAL,
    source          TEXT NOT NULL,
    FOREIGN KEY (progression_id) REFERENCES progressions(id)
);
CREATE INDEX idx_emo_prog ON progression_emotions(progression_id);

-- TIER 2: SONGS

CREATE TABLE songs (
    id              INTEGER PRIMARY KEY,
    title           TEXT,
    artist          TEXT,
    spotify_id      TEXT,
    genre           TEXT,
    release_date    TEXT,
    progression_id  TEXT,
    source          TEXT NOT NULL
);
CREATE INDEX idx_songs_prog ON songs(progression_id);
CREATE INDEX idx_songs_spotify ON songs(spotify_id);

CREATE TABLE song_notes (
    id           INTEGER PRIMARY KEY,
    song_id      INTEGER NOT NULL,
    pitch        INTEGER NOT NULL,
    beat         REAL    NOT NULL,
    length_beats REAL    NOT NULL,
    channel      INTEGER DEFAULT 0,
    role         TEXT    NOT NULL,
    FOREIGN KEY (song_id) REFERENCES songs(id)
);
CREATE INDEX idx_songnotes_song_role ON song_notes(song_id, role);

-- TIER 3: VERBATIM ANNOTATIONS (cached)

CREATE TABLE annotations (
    id            INTEGER PRIMARY KEY,
    subject_type  TEXT NOT NULL,
    subject_key   TEXT NOT NULL,
    field         TEXT NOT NULL,
    text          TEXT NOT NULL,
    source_url    TEXT,
    source_name   TEXT NOT NULL,
    fetched_at    TEXT NOT NULL,
    UNIQUE(subject_type, subject_key, field)
);
CREATE INDEX idx_annot_subject ON annotations(subject_type, subject_key);

-- METADATA

CREATE TABLE db_meta (
    key   TEXT PRIMARY KEY,
    value TEXT
);
"""

def build():
    if DB.exists():
        DB.unlink()
        for suffix in ("-wal", "-shm"):
            side = Path(str(DB) + suffix)
            if side.exists():
                side.unlink()
    conn = sqlite3.connect(DB)
    conn.executescript(SCHEMA)
    conn.execute("INSERT OR REPLACE INTO db_meta(key,value) VALUES('schema_version','1')")
    conn.commit()
    tables = [r[0] for r in conn.execute(
        "SELECT name FROM sqlite_master WHERE type='table' ORDER BY name"
    ).fetchall()]
    print(f"Database: {DB}")
    print(f"Size:     {DB.stat().st_size} bytes")
    print(f"Tables:   {', '.join(tables)}")
    conn.close()

if __name__ == "__main__":
    build()