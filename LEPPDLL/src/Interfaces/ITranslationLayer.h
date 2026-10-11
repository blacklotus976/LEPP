// // ITranslationLayer.h
// #pragma once
// #include <string>
// #include <map>
// #include <optional>
// #include <any>
// #include <cstddef>
// #include "IVisualizable.h"

// // The domain a component produces or consumes. The control panel uses this to
// // detect a mismatch between two adjacent pipeline stages (e.g. an Audio-domain
// // input feeding a Notes-domain engine) and surface a non-crashing notification
// // instead of wiring them together wrong.
// enum class SignalDomain {
//     Audio,   // raw audio samples (soundcard capture, live guitar input, ...)
//     Notes,   // discrete note on/off + velocity events (keyboard, MIDI, fretboard, ...)
//     Control  // generic control/automation data (future: CC, modulation, ...)
// };

// // Sits between an input source and a music engine when their domains don't
// // already match — e.g. a pitch-to-MIDI bridge (Audio -> Notes) so a soundcard
// // input can still drive a notes-only engine. Deliberately left with no
// // concrete implementations yet: "None" (a null layer pointer wherever this
// // type is used) is the only option today. When inputDomain() == outputDomain()
// // of the two things it's sitting between, no translation layer is needed at
// // all; the control panel only asks for one when they differ.
// // Every swappable component in this app is an IVisualizable (screen show/
// // hide, the same SELECT+SHOW contract the control panel draws for
// // everything) — a translation layer is no exception, even though "None" is
// // the only implementation today: its own init(params) already matches
// // IVisualizable's exactly, so this is a clean single-override, nothing else
// // to add for the one real implementation (VST3NoteTranslationLayer).
// class ITranslationLayer : public IVisualizable {
// public:
//     virtual ~ITranslationLayer() = default;

//     virtual bool init(const std::map<std::string, std::string>& params) override = 0;

//     virtual SignalDomain inputDomain() const = 0;
//     virtual SignalDomain outputDomain() const = 0;

//     // Audio-domain passthrough (e.g. pitch detection -> note stream). Only
//     // called when inputDomain() == SignalDomain::Audio.
//     virtual void processAudio(const float* buffer, size_t frameCount) {}

//     // Notes-domain passthrough (e.g. an arpeggiator: notes -> notes). Only
//     // called when inputDomain() == SignalDomain::Notes.
//     virtual void processNote(const std::string& noteName, bool isDown,
//                               std::optional<double> timeToNextNote,
//                               const std::any& extra) {}

//     virtual const char* name() const = 0;
// };






#pragma once
#include "IMusicEngine.h"
#include <string>
#include <optional>
#include <any>
#include <cstddef>
#include <stdexcept>

// InputEvent — unchanged payload shape, kept in this header as before.
struct InputEvent {
    enum class Kind { None, MidiNote, NamedNote, Audio };
    Kind kind = Kind::None;
    int midiNote = 0;
    std::string name;
    bool isDown = false;
    int velocity127 = 127;
    int channel = 0;
    std::optional<double> timeToNextNote;
    std::any extra;
    const float* audio = nullptr;
    size_t audioFrames = 0;
};

// A translation layer is a PURE FUNCTION: given whatever an input handler
// produced, mutate the event in place so the audio API can consume it
// directly. No engine. No sink. No state. No lock. Nothing held across
// calls. That is the entire contract, deliberately.
//
// The panel calls transform() once per event on the input thread, then
// calls api->noteOn/noteOff with the mutated event. The layer never
// dispatches; it only reshapes. This is why swapping the layer never
// requires touching the engine, the input, or the API.
class ITranslationLayer {
public:
    virtual ~ITranslationLayer() = default;

    // Mutate `ev` in place. Const because implementations have no state.
    virtual void transform(InputEvent& ev) const = 0;

    // ── Raw event path (external/SDK callers) ───────────────────────────────
    // transform() above only ever runs for the typed/internal InputEvent
    // path. An external caller's raw `const void*` bypasses InputEvent
    // entirely (it never gets constructed) and goes through this instead.
    // Default is a pass-through no-op -- Runtime::noteOnRaw() calls this
    // then hands the SAME pointer to the engine's own noteOnRaw() unchanged,
    // so "None" (and every existing layer) behaves exactly as if this layer
    // weren't in the raw path at all. Only a layer that needs to reshape
    // raw external calls (e.g. VST3NoteTranslationLayer) overrides it.
    virtual void transformRaw(const void* /*anything*/) const {}

    virtual const char* name() const = 0;
};