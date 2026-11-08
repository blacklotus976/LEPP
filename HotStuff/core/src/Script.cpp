#include "hotstuff/Script.h"
#include "hotstuff/Phonemes.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace hotstuff {

int EventLibrary::find(const std::string& name) const {
    for (size_t i = 0; i < events.size(); ++i) if (events[i].name == name) return (int)i;
    return -1;
}

namespace {
bool isVowelLetter(char c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == 'y'; }
void push(std::vector<WeightedPhoneme>& out, const char* sym, float w) {
    int i = phonemeIndex(sym);
    if (i < 0) return;
    if (!out.empty() && out.back().phoneme == i) { out.back().weight += w; return; }
    out.push_back({i, w});
}
std::string lower(std::string s) { for (auto& c : s) c = (char)std::tolower((unsigned char)c); return s; }
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
} // namespace

// Spelling rules: pure-vowel (Greek/Italian) values, plus the English digraphs
// people use when they shout names. A run of the same letter is ONE sound
// held for N units ("ooooo" = a long UW, weight 5). Exceptions: "oo" -> UW,
// "ee" -> IY (English). [XX] inserts an explicit phoneme, ',' or '_' a pause.
std::vector<WeightedPhoneme> spellToPhonemes(const std::string& textIn, std::string* err) {
    std::vector<WeightedPhoneme> out;
    std::string s = lower(textIn);
    size_t i = 0;
    auto runLen = [&](size_t at) { size_t j = at; while (j < s.size() && s[j] == s[at]) ++j; return j - at; };
    while (i < s.size()) {
        char c = s[i];
        if (c == '[') {
            size_t j = s.find(']', i);
            if (j == std::string::npos) { if (err) *err = "unclosed ["; break; }
            std::string sym = textIn.substr(i + 1, j - i - 1);
            for (auto& ch : sym) ch = (char)std::toupper((unsigned char)ch);
            float w = 1;
            size_t colon = sym.find(':');
            if (colon != std::string::npos) { w = std::stof(sym.substr(colon + 1)); sym = sym.substr(0, colon); }
            if (phonemeIndex(sym) < 0 && err) *err = "unknown phoneme [" + sym + "]";
            push(out, sym.c_str(), w);
            i = j + 1; continue;
        }
        if (c == ',' || c == '_' || c == '.') { size_t n = runLen(i); push(out, "_", 0.5f * n); i += n; continue; }
        if (!std::isalpha((unsigned char)c)) { ++i; continue; }   // spaces, !, ? -> connected speech
        size_t n = runLen(i);
        char nx = (i + n < s.size()) ? s[i + n] : 0;
        auto two = [&](const char* d) { return s.compare(i, 2, d) == 0; };
        if (two("sh"))      { push(out, "SH", 1); i += 2; continue; }
        if (two("ch"))      { push(out, "T", 0.4f); push(out, "SH", 0.8f); i += 2; continue; }
        if (two("th"))      { push(out, "TH", 1); i += 2; continue; }
        if (two("ph"))      { push(out, "F", 1); i += 2; continue; }
        if (two("ng"))      { push(out, "NG", 1); i += 2; continue; }
        if (two("ck"))      { push(out, "K", 1); i += 2; continue; }
        if (two("qu"))      { push(out, "K", 1); push(out, "W", 1); i += 2; continue; }
        float w = (float)n;
        switch (c) {
            case 'a': push(out, "AA", w); break;
            case 'e': push(out, n >= 2 ? "IY" : "EH", w); break;
            case 'i': push(out, "IY", w); break;
            case 'o': push(out, n >= 2 ? "UW" : "OW", w); break;
            case 'u': push(out, "UW", w); break;
            case 'y': push(out, (nx && isVowelLetter(nx)) ? "Y" : "IY", w); break;
            case 'b': push(out, "B", w); break;
            case 'c': push(out, (nx == 'e' || nx == 'i' || nx == 'y') ? "S" : "K", w); break;
            case 'd': push(out, "D", w); break;
            case 'f': push(out, "F", w); break;
            case 'g': push(out, "G", w); break;
            case 'h': push(out, "HH", w); break;
            case 'j': push(out, "D", 0.4f); push(out, "ZH", w * 0.8f); break;
            case 'k': push(out, "K", w); break;
            case 'l': push(out, "L", w); break;
            case 'm': push(out, "M", w); break;
            case 'n': push(out, "N", w); break;
            case 'p': push(out, "P", w); break;
            case 'q': push(out, "K", w); break;
            case 'r': push(out, n >= 2 ? "RR" : "R", w); break;   // one r: the English r; rr: a rolled trill, longer with more r's
            case 's': push(out, "S", w); break;
            case 't': push(out, "T", w); break;
            case 'v': push(out, "V", w); break;
            case 'w': push(out, "W", w); break;
            case 'x': push(out, "K", 0.6f); push(out, "S", w); break;
            case 'z': push(out, "Z", w); break;
        }
        i += n;
    }
    return out;
}

std::vector<WeightedPhoneme> parsePhonemeList(const std::string& text, std::string* err) {
    std::vector<WeightedPhoneme> out;
    std::istringstream in(text);
    std::string tok;
    while (in >> tok) {
        float w = 1;
        size_t colon = tok.find(':');
        std::string sym = tok.substr(0, colon);
        for (auto& ch : sym) ch = (char)std::toupper((unsigned char)ch);
        if (colon != std::string::npos) { try { w = std::stof(tok.substr(colon + 1)); } catch (...) {} }
        int idx = phonemeIndex(sym);
        if (idx < 0) { if (err) *err = "unknown phoneme " + sym; continue; }
        out.push_back({idx, std::max(0.01f, w)});
    }
    return out;
}

std::string describe(const std::vector<WeightedPhoneme>& w) {
    std::string s;
    auto& t = phonemeTable();
    for (auto& p : w) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%s%s:%g", s.empty() ? "" : " ", t[p.phoneme].sym, p.weight);
        s += buf;
    }
    return s;
}

void layout(Event& e, const std::vector<WeightedPhoneme>& w) {
    e.segments.clear();
    float total = 0; for (auto& p : w) total += p.weight;
    if (total <= 0) return;
    float acc = 0;
    for (auto& p : w) {
        float t0 = acc / total * e.durationMs;
        acc += p.weight;
        e.segments.push_back({p.phoneme, t0, acc / total * e.durationMs});
    }
}

Event makeSayEvent(const std::string& name, const std::string& text, float durationMs) {
    Event e; e.name = name; e.durationMs = durationMs; e.sourceText = "say " + text;
    layout(e, spellToPhonemes(text));
    return e;
}

static bool parseAssignments(std::istringstream& in, uint32_t& mask, Pose& pose, std::string& err) {
    std::string tok;
    while (in >> tok) {
        size_t eq = tok.find('=');
        if (eq == std::string::npos) { err = "expected name=value, got " + tok; return false; }
        int a = artFromName(tok.substr(0, eq).c_str());
        if (a < 0) { err = "unknown articulator " + tok.substr(0, eq); return false; }
        try { pose[a] = std::stof(tok.substr(eq + 1)); } catch (...) { err = "bad value " + tok; return false; }
        mask |= 1u << a;
    }
    return true;
}

static thread_local std::string g_scriptDir;    // files named in a library are next to it

EventLibrary parseLibrary(const std::string& text) {
    EventLibrary lib;
    std::istringstream all(text);
    std::string line;
    int lineNo = 0;
    Event* cur = nullptr;
    std::vector<WeightedPhoneme> pending;
    bool havePending = false;
    auto finish = [&]() {
        if (cur && havePending) layout(*cur, pending);
        havePending = false; pending.clear();
        if (cur) std::sort(cur->keys.begin(), cur->keys.end(), [](const Keyframe& a, const Keyframe& b) { return a.t < b.t; });
    };
    while (std::getline(all, line)) {
        ++lineNo;
        size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        line = trim(line);
        if (line.empty()) continue;
        std::istringstream in(line);
        std::string cmd; in >> cmd; cmd = lower(cmd);
        std::string rest; std::getline(in, rest); rest = trim(rest);
        std::istringstream rs(rest);
        auto error = [&](const std::string& m) { lib.errors.push_back("line " + std::to_string(lineNo) + ": " + m); };
        if (cmd == "event") {
            finish();
            lib.events.emplace_back();
            cur = &lib.events.back();
            cur->name = rest.empty() ? "event" + std::to_string(lib.events.size()) : rest;
            continue;
        }
        if (!cur) { error("'" + cmd + "' outside an event"); continue; }
        if (cmd == "duration") {
            try { cur->durationMs = std::max(10.f, std::stof(rest)); } catch (...) { error("bad duration"); }
        } else if (cmd == "say") {
            std::string e; pending = spellToPhonemes(rest, &e); havePending = true;
            cur->sourceText = "say " + rest;
            if (!e.empty()) error(e);
        } else if (cmd == "phonemes") {
            std::string e; pending = parsePhonemeList(rest, &e); havePending = true;
            cur->sourceText = "phonemes " + rest;
            if (!e.empty()) error(e);
        } else if (cmd == "shapes") {
            std::ifstream tf(g_scriptDir + rest);
            if (!tf) { error("cannot open shapes " + rest); continue; }
            cur->shapes.clear(); tf >> cur->shapeStepMs;
            std::string row; bool bad = false;
            while (std::getline(tf, row)) {
                std::istringstream rs(row); ShapeFrame fr{}; int have = 0; float val;
                while (rs >> val) { if (have == 0) fr.gain = val; else if (have == 1) fr.voiced = val; else if (have - 2 < kShapeSections) fr.area[have - 2] = val; ++have; }
                if (have == 0) continue;
                if (have != 2 + kShapeSections) { bad = true; break; }
                cur->shapes.push_back(fr);
            }
            if (bad) { cur->shapes.clear(); error("shapes " + rest + " is from an older tube: run tools/make_phrase.py again"); }
        } else if (cmd == "track") {
            std::istringstream tl(rest); std::string tpath, tmode; tl >> tpath >> tmode;
            std::ifstream tf(g_scriptDir + tpath);
            if (!tf) { error("cannot open track " + tpath); continue; }
            cur->trackLevelOnly = lower(tmode) == "level";
            cur->track.clear(); tf >> cur->trackStepMs;
            TrackFrame fr{};
            while (tf >> fr.levelDb) { for (int a = 0; a < ART_COUNT; ++a) tf >> fr.pose[a]; if (tf) cur->track.push_back(fr); }
        } else if (cmd == "clock") {
            cur->clockWhilePlaying = lower(rest) == "playing";
        } else if (cmd == "loop") {
            cur->loop = lower(rest) == "on";
        } else if (cmd == "end") {
            cur->endHold = lower(rest) == "hold";
        } else if (cmd == "voice") {
            cur->voice = lower(rest) != "off";
        } else if (cmd == "pose") {
            std::string e;
            if (!parseAssignments(rs, cur->baseMask, cur->basePose, e)) error(e);
            cur->hasBasePose = true;
        } else if (cmd == "key") {
            Keyframe k{}; std::string e;
            if (!(rs >> k.t)) { error("key needs a time in ms"); continue; }
            if (!parseAssignments(rs, k.mask, k.pose, e)) error(e);
            cur->keys.push_back(k);
        } else if (cmd == "lfo") {
            std::string art, shape; Lfo l{}; l.offset = 0;
            rs >> art >> shape >> l.hz >> l.depth;
            if (!(rs >> l.offset)) l.offset = 0;
            l.art = artFromName(art.c_str());
            shape = lower(shape);
            l.shape = shape == "tri" || shape == "triangle" ? LfoShape::Triangle
                    : shape == "square" ? LfoShape::Square : shape == "saw" ? LfoShape::Saw : LfoShape::Sine;
            if (l.art < 0) error("unknown articulator " + art); else cur->lfos.push_back(l);
        } else {
            error("unknown command '" + cmd + "'");
        }
    }
    finish();
    return lib;
}

EventLibrary loadLibrary(const std::string& path) {
    { const size_t sl = path.find_last_of("\\/"); g_scriptDir = sl == std::string::npos ? std::string() : path.substr(0, sl + 1); }
    std::ifstream f(path, std::ios::binary);
    if (!f) { EventLibrary lib; lib.errors.push_back("cannot open " + path); return lib; }
    std::stringstream ss; ss << f.rdbuf();
    return parseLibrary(ss.str());
}

std::string serializeLibrary(const EventLibrary& lib) {
    std::ostringstream o;
    auto& t = phonemeTable();
    auto writePose = [&](uint32_t mask, const Pose& p) {
        for (int a = 0; a < ART_COUNT; ++a) if (mask & (1u << a)) o << ' ' << artName(a) << '=' << p[a];
    };
    for (auto& e : lib.events) {
        o << "event " << e.name << "\n  duration " << e.durationMs << "\n";
        if (!e.segments.empty()) {
            o << "  phonemes";
            for (auto& s : e.segments) o << ' ' << t[s.phoneme].sym << ':' << (s.t1 - s.t0);
            o << "\n";
        }
        if (e.clockWhilePlaying) o << "  clock playing\n";
        if (e.loop) o << "  loop on\n";
        if (e.endHold) o << "  end hold\n";
        if (!e.voice) o << "  voice off\n";
        if (e.hasBasePose) { o << "  pose"; writePose(e.baseMask, e.basePose); o << "\n"; }
        for (auto& k : e.keys) { o << "  key " << k.t; writePose(k.mask, k.pose); o << "\n"; }
        static const char* sh[] = {"sine", "triangle", "square", "saw"};
        for (auto& l : e.lfos) o << "  lfo " << artName(l.art) << ' ' << sh[(int)l.shape] << ' ' << l.hz << ' ' << l.depth << ' ' << l.offset << "\n";
        o << "\n";
    }
    return o.str();
}

} // namespace hotstuff
