// TheoryDatabase.cpp
#include "TheoryDatabase.h"
#include "sqlite3.h"
#include <iostream>

TheoryDatabase::TheoryDatabase() = default;

TheoryDatabase::~TheoryDatabase() {
    if (m_db) sqlite3_close(m_db);
}

bool TheoryDatabase::open(const std::string& path) {
    if (m_db) { sqlite3_close(m_db); m_db = nullptr; }
    int rc = sqlite3_open_v2(path.c_str(), &m_db, SQLITE_OPEN_READONLY, nullptr);
    if (rc != SQLITE_OK) {
        std::cerr << "[TheoryPractice] sqlite open failed: "
                  << (m_db ? sqlite3_errmsg(m_db) : "unknown") << std::endl;
        if (m_db) { sqlite3_close(m_db); m_db = nullptr; }
        return false;
    }
    return true;
}

static std::string col_text(sqlite3_stmt* st, int i) {
    auto p = sqlite3_column_text(st, i);
    return p ? reinterpret_cast<const char*>(p) : "";
}

std::vector<ChordRow> TheoryDatabase::loadChords() {
    std::vector<ChordRow> out;
    if (!m_db) return out;
    const char* sql =
        "SELECT id, root_pc, root_name, canonical, intervals, formula, aliases "
        "FROM chords ORDER BY root_pc, canonical";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        ChordRow r;
        r.id        = sqlite3_column_int(st, 0);
        r.root_pc   = sqlite3_column_int(st, 1);
        r.root_name = col_text(st, 2);
        r.canonical = col_text(st, 3);
        r.intervals = col_text(st, 4);
        r.formula   = col_text(st, 5);
        r.aliases   = col_text(st, 6);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(st);
    return out;
}

std::vector<ScaleRow> TheoryDatabase::loadScales() {
    std::vector<ScaleRow> out;
    if (!m_db) return out;
    const char* sql =
        "SELECT id, root_pc, root_name, canonical, intervals, pattern, aliases "
        "FROM scales ORDER BY root_pc, canonical";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        ScaleRow r;
        r.id        = sqlite3_column_int(st, 0);
        r.root_pc   = sqlite3_column_int(st, 1);
        r.root_name = col_text(st, 2);
        r.canonical = col_text(st, 3);
        r.intervals = col_text(st, 4);
        r.pattern   = col_text(st, 5);
        r.aliases   = col_text(st, 6);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(st);
    return out;
}

std::vector<ProgressionRow> TheoryDatabase::loadProgressions() {
    std::vector<ProgressionRow> out;
    if (!m_db) return out;
    const char* sql = "SELECT id, romans, category FROM progressions ORDER BY category, id";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        ProgressionRow r;
        r.id       = col_text(st, 0);
        r.romans   = col_text(st, 1);
        r.category = col_text(st, 2);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(st);
    return out;
}

bool TheoryDatabase::getChordAnnotation(const std::string& chord_type, Annotation& out) {
    if (!m_db) return false;
    const char* sql =
        "SELECT text, source_url, source_name FROM annotations "
        "WHERE subject_type='chord_type' AND subject_key=? LIMIT 1";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, chord_type.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        out.text        = col_text(st, 0);
        out.source_url  = col_text(st, 1);
        out.source_name = col_text(st, 2);
        ok = true;
    }
    sqlite3_finalize(st);
    return ok;
}

bool TheoryDatabase::getScaleAnnotation(const std::string& scale_type, Annotation& out) {
    if (!m_db) return false;
    const char* sql =
        "SELECT text, source_url, source_name FROM annotations "
        "WHERE subject_type='scale_type' AND subject_key=? LIMIT 1";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, scale_type.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        out.text        = col_text(st, 0);
        out.source_url  = col_text(st, 1);
        out.source_name = col_text(st, 2);
        ok = true;
    }
    sqlite3_finalize(st);
    return ok;
}

bool TheoryDatabase::getProgressionAnnotation(const std::string& prog_id, Annotation& out) {
    if (!m_db) return false;
    const char* sql =
        "SELECT text, source_url, source_name FROM annotations "
        "WHERE subject_type='progression' AND subject_key=? LIMIT 1";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, prog_id.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        out.text        = col_text(st, 0);
        out.source_url  = col_text(st, 1);
        out.source_name = col_text(st, 2);
        ok = true;
    }
    sqlite3_finalize(st);
    return ok;
}

std::string TheoryDatabase::getProgressionEmotions(const std::string& prog_id) {
    if (!m_db) return "";
    const char* sql =
        "SELECT emotion FROM progression_emotions "
        "WHERE progression_id=? ORDER BY score DESC";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return "";
    sqlite3_bind_text(st, 1, prog_id.c_str(), -1, SQLITE_TRANSIENT);
    std::string out;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (!out.empty()) out += ", ";
        out += col_text(st, 0);
    }
    sqlite3_finalize(st);
    return out;
}

bool TheoryDatabase::resolveRoman(const std::string& scale_type, const std::string& label, RomanResolved& out) {
    if (!m_db) return false;
    const char* sql =
        "SELECT quality, root_interval, chord_intervals FROM roman_numerals "
        "WHERE scale_type=? AND label=? LIMIT 1";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, scale_type.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, label.c_str(), -1, SQLITE_TRANSIENT);
    bool ok = false;
    if (sqlite3_step(st) == SQLITE_ROW) {
        out.quality         = col_text(st, 0);
        out.root_interval   = sqlite3_column_int(st, 1);
        out.chord_intervals = col_text(st, 2);
        ok = true;
    }
    sqlite3_finalize(st);
    return ok;
}

std::vector<SongRow> TheoryDatabase::loadSongsForProgression(const std::string& progression_id, int limit) {
    std::vector<SongRow> out;
    if (!m_db) return out;
    const char* sql =
        "SELECT id, title, key, progression_romans, emotion_tags, genre, progression_id "
        "FROM songs WHERE progression_id=? LIMIT ?";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_text(st, 1, progression_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, limit);
    while (sqlite3_step(st) == SQLITE_ROW) {
        SongRow r;
        r.id                 = sqlite3_column_int(st, 0);
        r.title              = col_text(st, 1);
        r.key                = col_text(st, 2);
        r.progression_romans = col_text(st, 3);
        r.emotion_tags       = col_text(st, 4);
        r.genre              = col_text(st, 5);
        r.progression_id     = col_text(st, 6);
        out.push_back(std::move(r));
    }
    sqlite3_finalize(st);
    return out;
}

std::vector<SongNote> TheoryDatabase::loadSongNotes(int song_id) {
    std::vector<SongNote> out;
    if (!m_db) return out;
    const char* sql =
        "SELECT pitch, beat, length_beats, channel FROM song_notes "
        "WHERE song_id=? AND role='progression' ORDER BY beat, pitch";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(m_db, sql, -1, &st, nullptr) != SQLITE_OK) return out;
    sqlite3_bind_int(st, 1, song_id);
    while (sqlite3_step(st) == SQLITE_ROW) {
        SongNote n;
        n.pitch        = sqlite3_column_int(st, 0);
        n.beat         = sqlite3_column_double(st, 1);
        n.length_beats = sqlite3_column_double(st, 2);
        n.channel      = sqlite3_column_int(st, 3);
        out.push_back(n);
    }
    sqlite3_finalize(st);
    return out;
}