#pragma once
#include "ITranslationLayer.h"
#include "VST3Common.h"
#include <string>

class VST3NoteTranslationLayer : public ITranslationLayer {
public:
    void transform(InputEvent& ev) const override {
        int pitch = 60;

        switch (ev.kind) {
            case InputEvent::Kind::MidiNote:
                if (ev.midiNote < 0)  throw std::runtime_error("VST3: pedals not routed (pitch-only)");
                if (ev.midiNote > 127) throw std::runtime_error("VST3: midi note out of range");
                pitch = ev.midiNote;
                break;

            case InputEvent::Kind::NamedNote: {
                if (ev.name == "sustain" || ev.name == "sostenuto" || ev.name == "soft")
                    throw std::runtime_error("VST3: pedal '" + ev.name + "' not routed");
                pitch = LEPP_VST3::noteNameToMidi(ev.name);
                if (pitch < 0 || pitch > 127)
                    throw std::runtime_error("VST3: cannot parse '" + ev.name + "'");
                break;
            }

            case InputEvent::Kind::Audio:
                throw std::runtime_error("VST3: audio not routed");
            default:
                throw std::runtime_error("VST3: empty event");
        }

        ev.kind = InputEvent::Kind::NamedNote;
        ev.name = "note_" + std::to_string(pitch);
    }
    const char* name() const override { return "VST3 Note Router"; }
};