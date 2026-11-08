// #pragma once
// #include <string>
// #include <optional>
// #include <map>
// #include <any>
// #include "IChannel.h"
// #include "IVisualizable.h"   

// class IMusicEngine : public IChannel{
// public:
//     virtual ~IMusicEngine() = default;

//     // 1. Initialization (Each engine decides HOW to load samples!)
//     virtual bool init(const std::string& samples_folder, const std::map<std::string, std::string>& params, bool openScreen = true) = 0;

//     // 2. Playback
//     virtual bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote) = 0;
//     virtual void noteOff(const std::string& noteName) = 0;

//     // 2b. Extended playback with an opaque, engine-defined payload.
//     //     This is the GENERIC extension point: any input can attach a typed
//     //     struct inside `extra`, and an engine that understands it casts and
//     //     uses it; every other engine inherits these default bodies, which
//     //     simply drop `extra` and behave like the plain note calls. This is
//     //     why no caller (e.g. GameEngine) ever needs to special-case an engine
//     //     type — it always passes `extra`, and polymorphism does the routing.
//     virtual bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote,
//                         const std::any& /*extra*/) {
//         return noteOn(noteName, timeToNextNote);
//     }
//     virtual void noteOff(const std::string& noteName, const std::any& /*extra*/) {
//         noteOff(noteName);
//     }

//     virtual bool noteOn(const std::string& noteName, float velocity, int channel,
//                         std::optional<double> timeToNextNote = std::nullopt,
//                         const std::any& extra = {}) {
//         return noteOn(noteName, timeToNextNote);
//     }
//     virtual void noteOff(const std::string& noteName, int channel,
//                          const std::any& extra = {}) {
//         noteOff(noteName);
//     }

//     // 3. DSP Render Block
//     virtual void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) = 0;

//     // 4. Cleanup
//     virtual void shutdown() = 0;


//     // --- UI management (each engine implements its own config window) ---
//     virtual void renderUI() = 0;                // main engine settings window
//     virtual void renderChannelUI() = 0;         // channel‑specific settings (optional)
//     virtual bool isUIVisible() const = 0;
//     virtual void setUIVisible(bool visible) = 0;
// };

// IMusicEngine.h
#pragma once
#include <string>
#include <optional>
#include <map>
#include <any>
#include "IChannel.h"
#include "IVisualizable.h"

class MidiDeck;   // Recording/MidiDeck.h

class IMusicEngine : public IChannel, public IVisualizable {
public:
    // The inside controller on this engine's screen. The bridge sets it; the engine never reads it.
    std::shared_ptr<MidiDeck> midiDeck;
    // A short note for the user when this engine cannot sound as it is ("" = all fine).
    virtual std::string statusNote() const { return ""; }
    // The highest rate this engine really runs at; 0 = whatever it is asked for.
    virtual int maxSampleRate() const { return 0; }
    // Built around one rate at compile time: anything else plays out of tune. 0 = it follows the rate.
    virtual int fixedSampleRate() const { return 0; }
    virtual ~IMusicEngine() = default;

    // ─── Engines implement init(folder, params) – the REAL init ──────────
    // The wrapper's init(folder, params, showScreen) calls this.
    // Both are named `init` – overloaded.

    // ─── Playback ─────────────────────────────────────────────────────────
    virtual bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote) = 0;
    virtual void noteOff(const std::string& noteName) = 0;

    virtual bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote,
                        const std::any& /*extra*/) {
        return noteOn(noteName, timeToNextNote);
    }
    virtual void noteOff(const std::string& noteName, const std::any& /*extra*/) {
        noteOff(noteName);
    }

    // Default bodies for engines that don't override the velocity+channel
    // overload: previously these called the plain 2-arg noteOn/noteOff,
    // which silently DROPPED both `channel` and `extra` — every note fired
    // through this path (e.g. from MidiEditorGame, which always calls the
    // 5-arg overload) landed on whatever that engine's own hardcoded
    // default channel is, regardless of what channel it was actually meant
    // for. Forward to the extra-aware overload instead, which at least
    // keeps `extra` alive; `channel` still can't be honored generically
    // here (the 2-arg engine API has no channel concept), which is exactly
    // why an engine that means to support multi-channel routing (like
    // SoundFontEngine) MUST override this 5-arg overload directly rather
    // than relying on this default.
    virtual bool noteOn(const std::string& noteName, float velocity, int channel,
                        std::optional<double> timeToNextNote = std::nullopt,
                        const std::any& extra = {}) {
        return noteOn(noteName, timeToNextNote, extra);
    }
    virtual void noteOff(const std::string& noteName, int channel,
                         const std::any& extra = {}) {
        noteOff(noteName, extra);
    }

    // ─── DSP ──────────────────────────────────────────────────────────────
    virtual void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) = 0;
    virtual void shutdown() = 0;

    // ── Pause / resume (freeze in place) ────────────────────────────────────
    // pause(): every currently-active voice freezes exactly where it is —
    // held sample-for-sample, not released or cut. While paused, noteOn/
    // noteOff must be no-ops (rejected, not queued). resume() continues every
    // frozen voice from precisely where it left off and starts accepting
    // note events again. Distinct from a stream-level pause (IAudioAPI::
    // setPlaybackState) or mute (IChannel::setChannelMute), which stop time
    // advancing at all or silence output — this keeps time moving for
    // everything BUT the frozen voices. Default no-op pair so existing
    // engines keep compiling; each engine implements this against its own
    // voice pool when it adds real pause support.
    virtual void pause() {}
    virtual void resume() {}
    virtual bool isPaused() const { return false; }

    // ── True per-channel isolated rendering (opt-in) ────────────────────────
    // Default false = "not supported": CoreSynthesisBridge falls back to its
    // normal single-mix renderBuffer() and applies every sound-effect stage
    // (including per-channel-parallel ones from the control panel's circuit
    // UI) sequentially to that one shared buffer — i.e. today, a "parallel"
    // stage is a UI/screen-management grouping, not audio-isolated DSP.
    // An engine that overrides this to render `channel` alone into its own
    // buffer (and returns true) is what the bridge needs to make the panel's
    // per-channel effect slots actually process that channel in isolation.
    // No engine implements this yet.
    virtual bool renderChannel(int /*channel*/, float* /*outputBuffer*/, size_t /*frameCount*/) { return false; }

    // Every channel at once, each into its OWN stereo buffer: outs[c] holds
    // 2*frameCount interleaved floats for channel c (0..channelCount-1),
    // overwritten. This is what per-channel effects use: the bridge renders
    // the channels apart, runs each channel's effects, then sums them.
    // Engines that cannot split their output keep the defaults.
    virtual bool canRenderChannels() const { return false; }
    virtual bool renderChannels(float* const* /*outs*/, int /*channelCount*/, size_t /*frameCount*/,
                                long long /*globalSampleCounter*/) { return false; }

    // ── Raw event path (external/SDK callers) ───────────────────────────────
    // Internal callers (inputs, translation layers, games -- all in this same
    // binary) keep using the typed noteOn/noteOff overloads above; they know
    // the engine's real C++ types and get zero-overhead, perfectly-typed
    // calls. External callers (an SDK consumer in a different binary) can't
    // know those types, so they go through this second, parallel path
    // instead: a single opaque `const void*` the engine casts to whatever
    // struct it declares support for (see e.g. SoundFontEngine's
    // SoundFontNoteRaw). Default bodies mean no existing engine needs to
    // change to keep compiling; only engines that want to accept external
    // calls override these and flip isRawAware() to true.
    virtual bool noteOnRaw(const void* /*anything*/) { return false; }
    virtual void noteOffRaw(const void* /*anything*/) {}
    virtual bool isRawAware() const { return false; }
};