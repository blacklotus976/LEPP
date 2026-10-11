#pragma once
#include "ITranslationLayer.h"
#include <array>

class MidiEventToVoiceManagerLayer : public ITranslationLayer {
public:
    void transform(InputEvent& ev) const override {
        if (ev.kind == InputEvent::Kind::NamedNote) return;
        if (ev.kind != InputEvent::Kind::MidiNote) return;

        ev.kind = InputEvent::Kind::NamedNote;
        if (ev.midiNote < 0) {
            ev.name = (ev.midiNote == -1) ? "sustain"
                    : (ev.midiNote == -2) ? "sostenuto"
                                          : "soft";
            return;
        }
        ev.name = kNames[ev.midiNote & 0x7F];
    }
    const char* name() const override { return "Keyboard/MIDI → LEPPEW"; }

private:
    static inline const std::array<std::string, 128> kNames = []{
        static const char* L[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
        std::array<std::string, 128> a;
        for (int i = 0; i < 128; ++i)
            a[i] = std::string("note_") + L[i % 12] + std::to_string(i / 12 - 1);
        return a;
    }();
};