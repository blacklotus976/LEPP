// TheoryDatabase.h — thin SQLite wrapper for theory_practice.db.
#pragma once
#include <string>
#include <vector>
#include <memory>
struct sqlite3;

struct ChordRow {
    int id = 0;
    int root_pc = 0;
    std::string root_name;
    std::string canonical;
    std::string intervals;   // JSON
    std::string formula;
    std::string aliases;     // JSON
};

struct ScaleRow {
    int id = 0;
    int root_pc = 0;
    std::string root_name;
    std::string canonical;
    std::string intervals;   // JSON
    std::string pattern;
    std::string aliases;     // JSON
};

struct ProgressionRow {
    std::string id;
    std::string romans;      // JSON
    std::string category;
};

struct Annotation {
    std::string text;
    std::string source_url;
    std::string source_name;
};

struct SongRow {
    int id = 0;
    std::string title;
    std::string key;
    std::string progression_romans; // JSON
    std::string emotion_tags;       // JSON
    std::string genre;
    std::string progression_id;
};

struct SongNote {
    int pitch = 0;
    double beat = 0.0;
    double length_beats = 1.0;
    int channel = 0;
};

struct RomanResolved {
    std::string quality;
    int root_interval = 0;
    std::string chord_intervals; // JSON
};

class TheoryDatabase {
public:
    TheoryDatabase();
    ~TheoryDatabase();

    bool open(const std::string& path);
    bool isOpen() const { return m_db != nullptr; }

    std::vector<ChordRow>       loadChords();
    std::vector<ScaleRow>       loadScales();
    std::vector<ProgressionRow> loadProgressions();
    std::vector<SongRow>        loadSongsForProgression(const std::string& progression_id, int limit = 20);

    bool getChordAnnotation(const std::string& chord_type, Annotation& out);
    bool getScaleAnnotation(const std::string& scale_type, Annotation& out);
    bool getProgressionAnnotation(const std::string& prog_id, Annotation& out);
    std::string getProgressionEmotions(const std::string& prog_id);

    bool resolveRoman(const std::string& scale_type, const std::string& label, RomanResolved& out);

    std::vector<SongNote> loadSongNotes(int song_id);

private:
    sqlite3* m_db = nullptr;
};