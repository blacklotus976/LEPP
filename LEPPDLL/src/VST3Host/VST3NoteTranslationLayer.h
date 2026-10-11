// VST3NoteTranslationLayer.h
// "A dedicated translation layer that receives MIDI or string note names
// from the API keyboard or MIDI and works it with VST3 plugins" — converts
// note-name/velocity note events into MIDI pitch + velocity and forwards to
// whatever sink is registered (normally a VST3InstrumentEngine's noteOn/
// noteOff). Domain in == Domain out == Notes: this isn't a cross-domain
// translator (audio<->notes, e.g. pitch detection, still doesn't exist — see
// ITranslationLayer.h's header comment), it's the shared place the note-name
// -> VST3-pitch conversion lives instead of being duplicated per adapter.
#pragma once
#include "ITranslationLayer.h"
#include "VST3Common.h"
#include <functional>

class VST3NoteTranslationLayer : public ITranslationLayer {
public:
    bool init(const std::map<std::string, std::string>&) override { return true; }
    SignalDomain inputDomain() const override { return SignalDomain::Notes; }
    SignalDomain outputDomain() const override { return SignalDomain::Notes; }

    using NoteSink = std::function<void(int midiPitch, float velocity, bool isOn)>;
    void setSink(NoteSink sink) { m_sink = std::move(sink); }

    // `extra` carries the real velocity as a float (0..1, normalized — the
    // same convention every engine's noteOn(name,velocity,...) expects) when
    // the caller has one; falls back to 0.85f only when it genuinely
    // doesn't (e.g. a note-off, or a caller with no real velocity to give).
    void processNote(const std::string& noteName, bool isDown,
                      std::optional<double> /*timeToNextNote*/, const std::any& extra) override {
        if (!m_sink) return;
        float velocity = 0.85f;
        if (extra.has_value()) {
            try { velocity = std::any_cast<float>(extra); } catch (const std::bad_any_cast&) {}
        }
        m_sink(LEPP_VST3::noteNameToMidi(noteName), velocity, isDown);
    }

    const char* name() const override { return "VST3 Note Router"; }

private:
    NoteSink m_sink;
};
