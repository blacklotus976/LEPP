// MidiDeck.cpp -- see MidiDeck.h.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "MidiDeck.h"
#include <windows.h>
#include <commdlg.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>

#pragma comment(lib, "comdlg32.lib")

namespace {
struct Raw { uint64_t tick; int order; uint8_t kind, channel, a, b; };

std::string noteName(int key) {
    static const char* n[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return std::string("note_") + n[key % 12] + std::to_string(key / 12 - 1);
}
} // namespace

void MidiDeck::setSinks(NoteSink notes, ProgramSink programs) {
    std::lock_guard<std::mutex> lk(m_m);
    m_notes = std::move(notes);
    m_programs = std::move(programs);
}

std::string MidiDeck::fileName() const { std::lock_guard<std::mutex> lk(m_m); return m_file; }
std::string MidiDeck::error() const { std::lock_guard<std::mutex> lk(m_m); return m_error; }

bool MidiDeck::load(const std::string& path, std::string& err) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    std::vector<uint8_t> d;
    if (f) d.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    const auto bad = [&](const char* why) { err = why; std::lock_guard<std::mutex> lk(m_m); m_error = err; return false; };
    if (d.size() < 14 || std::string(d.begin(), d.begin() + 4) != "MThd") return bad("Not a MIDI file.");
    const auto u16 = [&](size_t p) { return (d[p] << 8) | d[p + 1]; };
    const auto u32 = [&](size_t p) { return ((uint32_t)d[p] << 24) | (d[p + 1] << 16) | (d[p + 2] << 8) | d[p + 3]; };
    const int division = u16(12);
    if (division & 0x8000) return bad("SMPTE-timed MIDI files are not supported.");
    if (division <= 0) return bad("This MIDI file has no timing.");

    std::vector<Raw> raw;
    std::map<uint64_t, uint32_t> tempo;   // tick -> microseconds per beat
    int order = 0;
    size_t p = 8 + (size_t)u32(4);
    while (p + 8 <= d.size()) {
        const bool isTrack = d[p] == 'M' && d[p + 1] == 'T' && d[p + 2] == 'r' && d[p + 3] == 'k';
        const size_t len = u32(p + 4), start = p + 8, end = std::min(d.size(), start + len);
        p = start + len;
        if (!isTrack) continue;
        size_t q = start;
        uint64_t tick = 0;
        uint8_t status = 0;
        const auto vlq = [&](uint32_t& out) {
            out = 0;
            for (int i = 0; i < 4 && q < end; ++i) { const uint8_t b = d[q++]; out = (out << 7) | (b & 0x7F); if (!(b & 0x80)) return true; }
            return false;
        };
        while (q < end) {
            uint32_t delta;
            if (!vlq(delta)) break;
            tick += delta;
            if (q >= end) break;
            if (d[q] & 0x80) status = d[q++];
            if (status == 0xFF) {
                if (q >= end) break;
                const uint8_t type = d[q++];
                uint32_t n;
                if (!vlq(n) || q + n > end) break;
                if (type == 0x51 && n == 3) tempo[tick] = ((uint32_t)d[q] << 16) | (d[q + 1] << 8) | d[q + 2];
                q += n;
                status = 0;
            } else if (status == 0xF0 || status == 0xF7) {
                uint32_t n;
                if (!vlq(n) || q + n > end) break;
                q += n;
                status = 0;
            } else if (status >= 0x80 && status < 0xF0) {
                const int hi = status & 0xF0, ch = status & 0x0F;
                const int need = (hi == 0xC0 || hi == 0xD0) ? 1 : 2;
                if (q + need > end) break;
                const uint8_t a = d[q], b = need == 2 ? d[q + 1] : 0;
                q += need;
                if (hi == 0x90 && b > 0) raw.push_back({ tick, order++, 1, (uint8_t)ch, a, b });
                else if (hi == 0x80 || hi == 0x90) raw.push_back({ tick, order++, 0, (uint8_t)ch, a, 0 });
                else if (hi == 0xC0) raw.push_back({ tick, order++, 2, (uint8_t)ch, a, 0 });
            } else {
                break;   // a broken track: keep what was read
            }
        }
    }
    if (raw.empty()) return bad("This MIDI file has no notes.");
    // At one moment: programs first, then offs, then ons, or a repeat would cut itself.
    const auto rank = [](uint8_t k) { return k == 2 ? 0 : k == 0 ? 1 : 2; };
    std::sort(raw.begin(), raw.end(), [&](const Raw& x, const Raw& y) {
        if (x.tick != y.tick) return x.tick < y.tick;
        if (rank(x.kind) != rank(y.kind)) return rank(x.kind) < rank(y.kind);
        return x.order < y.order;
    });
    std::vector<Ev> ev;
    ev.reserve(raw.size());
    double sec = 0.0;
    uint64_t at = 0;
    uint32_t us = 500000;
    auto nextTempo = tempo.begin();
    int notes = 0;
    for (const Raw& r : raw) {
        while (nextTempo != tempo.end() && nextTempo->first <= r.tick) {
            sec += (double)(nextTempo->first - at) * us / division / 1e6;
            at = nextTempo->first;
            us = nextTempo->second;
            ++nextTempo;
        }
        const double t = sec + (double)(r.tick - at) * us / division / 1e6;
        ev.push_back({ t, r.kind, r.channel, r.a, r.b });
        notes += r.kind == 1;
    }
    if (notes == 0) return bad("This MIDI file has no notes.");

    stop();
    std::lock_guard<std::mutex> lk(m_m);
    m_length.store(ev.back().sec);
    m_noteCount.store(notes);
    m_events = std::move(ev);
    { const auto u = std::filesystem::u8path(path).filename().u8string(); m_file.assign(u.begin(), u.end()); }
    m_error.clear();
    return true;
}

bool MidiDeck::loadWithDialog() {
    char file[1024] = { 0 };
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFile = file;
    ofn.nMaxFile = sizeof(file);
    ofn.lpstrFilter = "MIDI files (*.mid;*.midi)\0*.mid;*.midi\0All files\0*.*\0";
    ofn.lpstrTitle = "Load a MIDI file for this engine to play";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&ofn)) return false;
    std::string err;
    return load(file, err);
}

void MidiDeck::play() {
    {
        std::lock_guard<std::mutex> lk(m_m);
        if (m_events.empty()) return;
    }
    if (m_playing.load()) return;
    if (m_thread.joinable()) { m_run.store(false); m_thread.join(); }
    if (m_pos.load() >= m_length.load()) m_pos.store(0.0);
    m_run.store(true);
    m_playing.store(true);
    m_thread = std::thread(&MidiDeck::run, this);
}
void MidiDeck::pause() {
    m_run.store(false);
    if (m_thread.joinable()) m_thread.join();
    m_playing.store(false);
}
void MidiDeck::stop() {
    pause();
    m_pos.store(0.0);
}

void MidiDeck::seek(double sec) {
    const bool was = playing();
    pause();                                   // the old notes are released on the way
    m_pos.store(std::clamp(sec, 0.0, std::max(0.0, m_length.load())));
    if (was) play();
}

void MidiDeck::releaseHeld() {
    NoteSink sink;
    { std::lock_guard<std::mutex> lk(m_m); sink = m_notes; }
    if (sink) for (const uint32_t h : m_held) sink(noteName((int)(h % 128)), 0.0f, (int)(h / 128), false);
    m_held.clear();
}

void MidiDeck::applyProgramsUpTo(double sec) {
    std::lock_guard<std::mutex> lk(m_m);
    if (!m_programs) return;
    int last[16];
    std::fill(std::begin(last), std::end(last), -1);
    for (const Ev& e : m_events) { if (e.sec > sec) break; if (e.kind == 2 && e.channel < 16) last[e.channel] = e.a; }
    for (int c = 0; c < 16; ++c) if (last[c] >= 0) m_programs(c, last[c]);
}

void MidiDeck::run() {
    timeBeginPeriod(1);
    using Clock = std::chrono::steady_clock;
    std::vector<Ev> ev;
    { std::lock_guard<std::mutex> lk(m_m); ev = m_events; }
    const auto locate = [&](double s) {
        return (size_t)(std::lower_bound(ev.begin(), ev.end(), s, [](const Ev& e, double v) { return e.sec < v; }) - ev.begin());
    };
    double pos = m_pos.load();
    size_t next = locate(pos);
    applyProgramsUpTo(pos);
    auto last = Clock::now();
    while (m_run.load()) {
        const auto now = Clock::now();
        pos += std::chrono::duration<double>(now - last).count();
        last = now;
        NoteSink notes; ProgramSink programs;
        { std::lock_guard<std::mutex> lk(m_m); notes = m_notes; programs = m_programs; }
        while (next < ev.size() && ev[next].sec <= pos) {
            const Ev& e = ev[next++];
            const uint32_t id = (uint32_t)e.channel * 128u + e.a;
            if (e.kind == 2) { if (programs) programs(e.channel, e.a); continue; }
            if (notes) notes(noteName(e.a), e.kind == 1 ? e.b / 127.0f : 0.0f, e.channel, e.kind == 1);
            if (e.kind == 1) m_held.push_back(id);
            else if (auto it = std::find(m_held.begin(), m_held.end(), id); it != m_held.end()) m_held.erase(it);
        }
        m_pos.store(pos);
        if (loop.load()) {                     // the looper: back to A at B
            const double a = m_loopA.load(), b = m_loopB.load();
            if (b > a && pos >= b) {
                releaseHeld();
                pos = a; next = locate(a); applyProgramsUpTo(a); m_pos.store(a);
                last = Clock::now();
                Sleep(1);
                continue;
            }
        }
        if (next >= ev.size()) {
            releaseHeld();
            if (!loop.load()) { m_pos.store(m_length.load()); break; }
            const double a = m_loopA.load();
            pos = a; next = locate(a); m_pos.store(a);
            last = Clock::now();
        }
        Sleep(1);
    }
    releaseHeld();
    m_playing.store(false);
    timeEndPeriod(1);
}
