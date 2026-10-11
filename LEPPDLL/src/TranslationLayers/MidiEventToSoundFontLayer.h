#pragma once
#include "ITranslationLayer.h"
#include <array>

// "C4" style names. One array index per note, zero allocation beyond the
// InputEvent::name assignment the caller already had to do anyway.
class MidiEventToSoundFontLayer : public ITranslationLayer {
public:
    void transform(InputEvent& ev) const override {
        if (ev.kind == InputEvent::Kind::NamedNote) return;     // already correct
        if (ev.kind != InputEvent::Kind::MidiNote) return;      // leave Audio/None alone

        ev.kind = InputEvent::Kind::NamedNote;
        if (ev.midiNote < 0) {
            ev.name = (ev.midiNote == -1) ? "sustain"
                    : (ev.midiNote == -2) ? "sostenuto"
                                          : "soft";
            return;
        }
        ev.name = kNames[ev.midiNote & 0x7F];
    }
    const char* name() const override { return "Keyboard/MIDI → SoundFont"; }

private:
    static inline const std::array<std::string, 128> kNames = []{
        static const char* L[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
        std::array<std::string, 128> a;
        for (int i = 0; i < 128; ++i)
            a[i] = std::string(L[i % 12]) + std::to_string(i / 12 - 1);
        return a;
    }();
};