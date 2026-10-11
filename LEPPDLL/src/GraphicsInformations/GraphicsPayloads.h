// GraphicsPayloads.h
// Shared cache payload layouts. NoteEventsTap.h and GuitarStringsTap.h both
// publish NoteEventPayload; WaveformTap.h publishes WaveformPayload. Pulled
// out to one header (rather than each tap defining its own private struct)
// so a consumer reading the cache's raw bytes back (LEPPFGame, or anything
// else reading via the DLL export) decodes the exact same layout instead of
// duplicating it blind.
#pragma once
#include <cstdint>

struct NoteEventPayload {
    char    name[32];
    uint8_t isOn;
    uint8_t pad[3];
    float   velocity;
    int32_t channel;
    int32_t pad2;
};

struct WaveformPayload {
    uint32_t count;
    uint32_t pad;
    float    peaks[32];
};
