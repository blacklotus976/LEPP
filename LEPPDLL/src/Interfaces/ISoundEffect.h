// ISoundEffect.h
// A post-render insert effect. The CoreSynthesisBridge owns an ordered chain of
// these and applies them, in place, to the engine's already-rendered audio:
//
//     engine.renderBuffer(out) -> effect[0].process(out) -> effect[1].process(out) -> ... -> audio API
//
// An EMPTY chain == "None" == exactly the current behavior (no processing), so
// any engine that doesn't ask for effects is unaffected. Effects are reusable
// across every engine (the amp can colour piano, EMA, guitar, or live input
// alike). Buffer contract: INTERLEAVED STEREO, 2*frameCount floats, in place.
#pragma once
#include <map>
#include <string>
#include <cstddef>
#include "IVisualizable.h"

// Every swappable component in this app is an IVisualizable — every existing
// ISoundEffect implementation (AmpEffect, WaterEffect, VST3EffectAdapter)
// already declared this separately (`: public ISoundEffect, public
// IVisualizable`); guaranteeing it here means a future effect can't forget
// it. init(params, sampleRate) below and IVisualizable::init(params) differ
// in arity (2-arg vs 1-arg) — that's not a clash, they're simply two
// distinct pure virtuals a concrete effect must both implement (every
// existing one already does).
class ISoundEffect : public IVisualizable {
public:
    virtual ~ISoundEffect() = default;

    // Configure from a flat string map (same convention as engines), given the
    // host sample rate. Return false to reject (the bridge then skips it).
    virtual bool init(const std::map<std::string, std::string>& params, int sampleRate) = 0;

    // Process in place. `buffer` holds `frameCount` stereo frames, interleaved
    // L,R,L,R,... (i.e. 2*frameCount floats).
    virtual void process(float* buffer, size_t frameCount) = 0;

    // Clear internal filter/delay state (e.g. on engine swap).
    virtual void reset() {}

    // ── Last-used settings, kept by the Runtime in "<name>_lepp_config" ──
    // Built-in effects: the current knob values as init() params; they are
    // fed back into init() the next time this effect is created.
    virtual std::map<std::string, std::string> currentSettings() const { return {}; }
    // Opaque state (VST3 plugins: the plugin's own component + controller
    // state). Saved as a binary blob, restored right after init().
    virtual bool saveState(std::string& /*blob*/) { return false; }
    virtual bool loadState(const std::string& /*blob*/) { return false; }

    virtual const char* name() const = 0;
};
