// TapRecord.h
// Fixed-size positional record. GraphicsWireTap fills whichever slots make
// sense for the IMusicEngine call it's forwarding. There is no opcode and no
// engine reference in here -- whichever IGraphicsInfo implementation reads
// this just looks at the positions IT expects for the engine it's bound to
// (see NoteEventsTap.h / WaveformTap.h / GuitarStringsTap.h). A mismatched
// implementation just reads garbage-looking zeros and its own onRecord()
// guard (e.g. "s0 empty -> not a note call") makes that a silent no-op.
#pragma once
#include <cstdint>

struct TapRecord {
    char     s0[64] = {};     // 0: note / string name
    float    f1     = 0.0f;   // 1: velocity / value
    int32_t  i2     = 0;      // 2: channel / index
    int32_t  i3     = 0;      // 3: on/off flag (1/0)
    uint32_t n4     = 0;      // 4: audio frame count
    float    buf[128] = {};   // 5: audio preview (L channel, trimmed)
    uint64_t u5     = 0;      // 6: spare (e.g. global sample counter)
    uint64_t u6     = 0;      // 7: spare
};
