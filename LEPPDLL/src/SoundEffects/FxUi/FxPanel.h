// FxPanel.h
// A raylib screen (lepp_fxui.exe) built from a list of rows: each row names a
// control and says how to read and write the value behind it. Engines and inputs
// use this so their screens need no table bookkeeping of their own.
#pragma once
#include "FxUiHost.h"
#include "IVisualizable.h"
#include "IMusicEngine.h"
#include "MidiDeck.h"
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fxpanel {

struct Row {
    std::string name, label, group;
    float lo = 0.f, hi = 1.f;
    fxui::Kind kind = fxui::Kind::Knob;
    std::vector<std::string> options;
    std::function<float()> get;
    std::function<void(float)> set;
};

inline Row knob(const std::string& label, const std::string& group, float lo, float hi,
                std::function<float()> get, std::function<void(float)> set) {
    Row r; r.name = label; r.label = label; r.group = group; r.lo = lo; r.hi = hi;
    r.get = std::move(get); r.set = std::move(set);
    return r;
}
inline Row knob(const std::string& label, const std::string& group, float& v, float lo, float hi) {
    float* p = &v;
    return knob(label, group, lo, hi, [p] { return *p; }, [p](float x) { *p = x; });
}
inline Row toggle(const std::string& label, const std::string& group,
                  std::function<float()> get, std::function<void(float)> set) {
    Row r = knob(label, group, 0.f, 1.f, std::move(get), std::move(set));
    r.kind = fxui::Kind::Toggle;
    return r;
}
inline Row selector(const std::string& label, const std::string& group, std::vector<std::string> options,
                    std::function<float()> get, std::function<void(float)> set) {
    Row r = knob(label, group, 0.f, (float)options.size() - 1.f, std::move(get), std::move(set));
    r.kind = fxui::Kind::Selector;
    r.options = std::move(options);
    return r;
}
inline Row button(const std::string& label, const std::string& group, std::function<void()> press) {
    Row r = knob(label, group, 0.f, 1.f, [] { return 0.f; }, [press = std::move(press)](float) { press(); });
    r.kind = fxui::Kind::Button;
    return r;
}

// tick and command may be empty. Both run on the screen's service thread.
inline bool open(FxUiHost& ui, IVisualizable* owner, const char* screen, const std::string& title, std::vector<Row> rows,
                 std::function<void(fxui::Shared&)> tick = {}, std::function<void(const fxui::Cmd&)> command = {}) {
    if (ui.isOpen()) return true;
    auto table = std::make_shared<std::vector<Row>>(std::move(rows));
    // An engine gets the MIDI deck strip, whatever else its screen has.
    IMusicEngine* engine = dynamic_cast<IMusicEngine*>(owner);
    std::shared_ptr<MidiDeck> deck = engine ? engine->midiDeck : nullptr;
    FxUiHost::Callbacks cb;
    cb.describe = [table, title, deck](fxui::Shared& s) {
        s.deckPresent = deck ? 1 : 0;
        sprintf_s(s.title, "%s", title.c_str());
        int k = 0;
        for (const Row& r : *table) {
            if (k >= fxui::kMaxParams) break;
            fxui::Param& p = s.params[k++];
            FxUiHost::setParam(p, r.name.c_str(), r.label.c_str(), r.group.c_str(), r.lo, r.hi, r.get(), r.kind);
            int n = 0;
            for (const std::string& o : r.options) {
                if (n >= fxui::kMaxOptions) break;
                strncpy_s(p.options[n++], sizeof(p.options[0]), o.c_str(), _TRUNCATE);
            }
            p.optionCount = (uint8_t)n;
        }
        s.paramCount = k;
    };
    cb.tick = [table, deck, tick = std::move(tick)](fxui::Shared& s) {
        if (deck) {
            s.deckPlaying = deck->playing(); s.deckLoop = deck->loop.load(); s.deckNotes = deck->noteCount();
            if (s.deckDrop[0]) {   // a .mid dropped on the screen
                std::string err, path(s.deckDrop, strnlen(s.deckDrop, sizeof(s.deckDrop)));
                s.deckDrop[0] = 0;
                deck->load(path, err);
            }
            s.deckPos = (float)deck->position(); s.deckLen = (float)deck->length();
            s.deckLoopA = (float)deck->loopA(); s.deckLoopB = (float)deck->loopB();
            const std::string err = deck->error();
            strncpy_s(s.deckFile, sizeof(s.deckFile), (err.empty() ? deck->fileName() : err).c_str(), _TRUNCATE);
        }
        const int n = std::min<int>(s.paramCount, (int)table->size());
        for (int i = 0; i < n; ++i) s.params[i].value = (*table)[(size_t)i].get();
        if (tick) tick(s);
    };
    cb.onChange = [table](int i, float v) { if (i >= 0 && i < (int)table->size()) (*table)[(size_t)i].set(v); };
    cb.onCommand = [deck, command = std::move(command)](const fxui::Cmd& c) {
        if (deck && c.kind >= fxui::DeckLoad && c.kind <= fxui::DeckLoopB) {
            switch (c.kind) {
                case fxui::DeckLoad: deck->loadWithDialog(); break;
                case fxui::DeckPlay: deck->toggle(); break;
                case fxui::DeckStop: deck->stop(); break;
                case fxui::DeckLoop: deck->loop.store(!deck->loop.load()); break;
                case fxui::DeckSeek: deck->seek(c.f); break;
                case fxui::DeckLoopA: deck->setLoopRange(c.f, deck->loopB()); break;
                case fxui::DeckLoopB: deck->setLoopRange(deck->loopA(), c.f); break;
                default: break;
            }
            return;
        }
        if (command) command(c);
    };
    cb.onSwitch = [owner] { owner->requestGraphicsSwitch(); };
    cb.onClosed = [owner] { owner->onScreenClosed(); };
    return ui.open(screen, std::move(cb));
}

inline void copyText(char* dst, size_t cap, const std::string& s) { strncpy_s(dst, cap, s.c_str(), _TRUNCATE); }

} // namespace fxpanel
