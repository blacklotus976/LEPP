// // src/IAudioAPI.h
// #pragma once
// #include <string>
// #include <map>
// #include <vector>
// #include <memory>
// #include <optional>
// #include <any>
// #include "Config.h" // Includes the necessary NoteInstance/ADSR types
// #include "ENGINES_PARAMS.h" // For SAMPLE_RATE
// #include "IMusicEngine.h" // For the IMusicEngine interface
// #include "ISoundEffect.h"
// #include "IVisualizable.h"


// // Type for sample data pre-loaded into memory (Key: "C4", Value: raw float data)
// // using SampleDataMap = SampleStorage;

// // Every swappable component in this app is an IVisualizable — an audio API
// // backend is no exception, even though none of PortAudioAPI/WasapiAPI/AsioAPI
// // have a custom screen yet: they all get IVisualizable's default "settings"
// // panel (SHOW/HIDE just works) for free. IAudioAPI's real lifecycle method is
// // named initialize() (not init()) because it also takes ownership of the
// // engine — IVisualizable::init(params) is satisfied here with a plain
// // default body so no backend needs to implement it separately; a backend
// // that eventually wants a real custom screen (e.g. an output-device picker)
// // overrides createScreen() the normal way.
// class IAudioAPI : public IVisualizable {
// public:
//     // Virtual destructor is critical for base classes (polymorphism)
//     virtual ~IAudioAPI() = default;

//     bool init(const std::map<std::string, std::string>& /*params*/) override { return true; }

//     // --- Core Lifecycle ---
//     // Init: Starts the audio stream, sets sample rate, buffer size, and provides samples
//     virtual bool initialize(std::unique_ptr<IMusicEngine> synth_engine,  const std::map<std::string, std::string>& params, const std::map<std::string, std::string>& synth_params) = 0;

//     // Cleanup: Handled by the virtual destructor.

//     // --- Real-Time Control ---
//     // Tells the audio thread to start a voice instance
//     virtual void noteOn(const std::string& noteName, std::optional<double> timeToNextNote) = 0;

//     // Tells the audio thread to start the release phase on a voice
//     virtual void noteOff(const std::string& note_name) = 0;

//     // Extended variants carrying an opaque engine-defined payload. Default
//     // bodies drop `extra` (so any API that doesn't care still compiles); the
//     // real backends override these to forward `extra` down to the engine.
//     virtual void noteOn(const std::string& noteName, std::optional<double> timeToNextNote,
//                         const std::any& /*extra*/) {
//         noteOn(noteName, timeToNextNote);
//     }
//     virtual void noteOff(const std::string& note_name, const std::any& /*extra*/) {
//         noteOff(note_name);
//     }

//     // Real-velocity variant. Default body drops velocity (falls back to the
//     // plain 2-arg noteOn, matching the `extra`-dropping default pattern
//     // above) so any backend that doesn't override this still compiles; the
//     // real backends override it to forward the actual velocity down through
//     // CoreSynthesisBridge to the engine instead of it being hardcoded there.
//     virtual void noteOn(const std::string& noteName, float /*velocity*/, int /*channel*/,
//                         std::optional<double> timeToNextNote, const std::any& extra) {
//         noteOn(noteName, timeToNextNote, extra);
//     }

//     // Channel-aware noteOff — the noteOff-side counterpart of the velocity+
//     // channel noteOn above. This was MISSING entirely until now: every
//     // noteOff path through this interface silently hardcoded channel 0
//     // (see CoreSynthesisBridge::noteOff(name)/(name,extra)), which is fine
//     // for single-channel callers but wrong for anything genuinely
//     // multi-channel (MidiEditorGame's playback/preview in particular).
//     // Default body drops `channel` (falls back to the extra-aware 2-arg
//     // overload) so any backend that doesn't override this still compiles;
//     // the real backends override it to forward the channel down through
//     // CoreSynthesisBridge to the engine.
//     virtual void noteOff(const std::string& noteName, int /*channel*/, const std::any& extra) {
//         noteOff(noteName, extra);
//     }

//     // --- Global State ---
//     // Pauses or resumes the entire stream
//     virtual void setPlaybackState(bool is_playing) = 0;
//     // Default implementation – returns the stored engine pointer
//     virtual IMusicEngine* getEngine() { return m_engine; }

//     // --- Engine-level default recording (WAV + notes TXT) ---
//     // Default no-op bodies so any backend that doesn't wire a bridge still
//     // compiles; PortAudioAPI/WasapiAPI/AsioAPI override these to forward to
//     // their CoreSynthesisBridge (which owns the actual implementation).
//     virtual bool startRecording() { return false; }
//     virtual void stopRecording() {}
//     virtual bool isRecording() const { return false; }

//     // --- Live effect-chain mutation (the control panel's sequential circuit) ---
//     // Opaque size_t handle (0 == unsupported/failed) instead of exposing
//     // CoreSynthesisBridge's own handle type here, so this interface stays
//     // implementation-agnostic — a hypothetical backend with no bridge at all
//     // just keeps the default "unsupported" bodies.
//     virtual int getSampleRate() const { return SAMPLE_RATE; }
//     virtual size_t addEffectStage(std::unique_ptr<ISoundEffect> /*fx*/, std::optional<int> /*channelIndex*/ = std::nullopt) { return 0; }
//     virtual void removeEffectStage(size_t /*stageId*/) {}

//         // Swap the running engine in place. The stream stays open; the audio
//     // callback never stops; only the engine object behind the bridge is
//     // replaced. Default declines so a backend without a bridge still
//     // compiles — the panel then falls back to a full API rebuild.
//     virtual bool swapEngine(std::unique_ptr<IMusicEngine> /*newEngine*/,
//                             const std::map<std::string, std::string>& /*params*/) {
//         return false;
//     }

// protected:
//     IMusicEngine* m_engine = nullptr;   // raw pointer, owned by the bridge/derived  
// };





#pragma once
#include <string>
#include <map>
#include <vector>
#include <memory>
#include <optional>
#include <any>
#include <atomic>
#include "Config.h"
#include "ENGINES_PARAMS.h"
#include "IMusicEngine.h"
#include "ISoundEffect.h"
#include "IVisualizable.h"
#include "CoreSynthesisBridge.h"

class IAudioAPI : public IVisualizable {
public:
    virtual ~IAudioAPI() = default;

    bool init(const std::map<std::string, std::string>&) override { return true; }

    // The ONLY method each backend implements: open its own stream.
    virtual bool initialize(std::unique_ptr<IMusicEngine> synth_engine,
                            const std::map<std::string, std::string>& params,
                            const std::map<std::string, std::string>& synth_params) = 0;

    // ── Everything below is shared — no backend overrides these ──────────
    void noteOn (const std::string& n, std::optional<double> t) { synth.noteOn(n, t); }
    void noteOff(const std::string& n)                         { synth.noteOff(n); }
    void noteOn (const std::string& n, std::optional<double> t, const std::any& e) { synth.noteOn(n, t, e); }
    void noteOff(const std::string& n, const std::any& e)                          { synth.noteOff(n, e); }
    void noteOn (const std::string& n, float v, int ch, std::optional<double> t, const std::any& e) {
        synth.noteOn(n, v, ch, t, e);
    }
    void noteOff(const std::string& n, int ch, const std::any& e) {
        synth.noteOff(n, ch, e);
    }

    bool noteOnRaw(const void* p)  { return synth.noteOnRaw(p); }
    void noteOffRaw(const void* p) { synth.noteOffRaw(p); }
    void noteRawCopy(bool isOn, const void* data, size_t size) { synth.noteRawCopy(isOn, data, size); }

    void setPlaybackState(bool playing) { m_isPlaying.store(playing); }

    IMusicEngine* getEngine() { return synth.getActiveEngine(); }

    bool swapEngine(std::unique_ptr<IMusicEngine> engine,
                    const std::map<std::string, std::string>& params) {
        return synth.swapEngine(std::move(engine), params);
    }

    bool startRecording()  { return synth.startRecording(); }
    bool startRecording(lepp_rec::SampleFormat f) { return synth.startRecording(f); }
    void setLooper(lepp_rec::Looper* l) { synth.setLooper(l); }
    void stopRecording()   { synth.stopRecording(); }
    bool isRecording() const { return synth.isRecording(); }
    bool startTake(lepp_rec::SampleFormat f, long long armFrame, bool stems) { return synth.startTake(f, armFrame, stems); }
    long long framesUntilTakeStarts() const { return synth.framesUntilTakeStarts(); }
    const std::string& lastTakeStamp() const { return synth.lastTakeStamp(); }
    long long currentFrame() const { return synth.currentFrame(); }

    // Engine groups + studio pieces, all owned by the Runtime (see the bridge).
    void setGroups(lepp_rec::GroupMix* mainMix, const std::vector<CoreSynthesisBridge::Group>& groups) {
        synth.setGroups(mainMix, groups);
    }
    void setMetronome(lepp_rec::Metronome* m) { synth.setMetronome(m); }
    void setTakePlayer(lepp_rec::TakePlayer* p) { synth.setTakePlayer(p); }
    void setTakeRecorder(lepp_rec::TakeRecorder* r) { synth.setTakeRecorder(r); }
    void syncWithAudio() { synth.syncWithAudio(); }
    CoreSynthesisBridge& bridge() { return synth; }

    int getSampleRate() const { return synth.sampleRate(); }
    size_t addEffectStage(std::unique_ptr<ISoundEffect> fx,
                          std::optional<int> channelIndex = std::nullopt) {
        return synth.addEffectStage(std::move(fx), channelIndex).id;
    }
    void removeEffectStage(size_t stageId) { synth.removeEffectStage({stageId}); }

    // The output device went away (unplugged) or Windows switched its default
    // output: the Runtime re-opens this API on the host thread (flushPendingDestroy).
    bool needsReopen() const { return m_needsReopen.load(); }

protected:
    CoreSynthesisBridge synth;         // one bridge on the base
    std::atomic<bool>   m_isPlaying{true};
    std::atomic<bool>   m_needsReopen{false};
};
