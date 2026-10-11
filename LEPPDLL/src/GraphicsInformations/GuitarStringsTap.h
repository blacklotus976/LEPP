// GuitarStringsTap.h
// GraphicsInfo implementation for GuitarStringEngine. Same slot-reading as
// NoteEventsTap (positions 0-3) -- the guitar engine's pluck/mute calls
// still come through noteOn/noteOff with a name + velocity + channel, same
// as any other note-shaped engine. A separate implementation file (not
// reused code from NoteEventsTap) per the design: each implementation is
// bound to ONE engine and is free to interpret its fields differently later
// without touching the SoundFont/LEPPEW path.
#pragma once
#include "IGraphicsInfo.h"
#include "GraphicsPayloads.h"
#include <cstring>

class GuitarStringsTap final : public IGraphicsInfo {
protected:
    void onRecord(const TapRecord& r) override {
        if (r.s0[0] == '\0') return;
        NoteEventPayload p{};
        std::strncpy(p.name, r.s0, sizeof(p.name) - 1);
        p.isOn     = r.i3 ? 1 : 0;
        p.velocity = r.f1;
        p.channel  = r.i2;
        publish({ &p, sizeof(p) });
    }
};
