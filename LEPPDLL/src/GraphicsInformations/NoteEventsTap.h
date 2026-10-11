// NoteEventsTap.h
// GraphicsInfo implementation for SoundFontEngine / LEPPEW (VoiceManager).
// Reads TapRecord positions 0-3 (name, velocity, channel, on/off). Doesn't
// know it's bound to SoundFont/LEPPEW specifically -- just reads those
// slots and, if s0 looks like a note (non-empty), publishes a
// NoteEventPayload. Never inherits IMusicEngine; never sees which function
// was actually called on the real engine.
#pragma once
#include "IGraphicsInfo.h"
#include "GraphicsPayloads.h"
#include <cstring>

class NoteEventsTap final : public IGraphicsInfo {
protected:
    void onRecord(const TapRecord& r) override {
        if (r.s0[0] == '\0') return; // nothing at position 0 -> not a note call, ignore
        NoteEventPayload p{};
        std::strncpy(p.name, r.s0, sizeof(p.name) - 1);
        p.isOn     = r.i3 ? 1 : 0;
        p.velocity = r.f1;
        p.channel  = r.i2;
        publish({ &p, sizeof(p) });
    }
};
