/* LeppPedal.h  --  the LEPP pedal interface, version 1.
 *
 * A pedal is a plain C module inside a DLL. The host (LEPP-Amp) loads every DLL in its pedals folder at start, asks each
 * for its pedals, and from then on only ever calls the function table below. Plain C on purpose: a DLL built with any
 * compiler (or language) that can export C functions works, and nothing about C++ classes, exceptions or allocators
 * crosses the line.
 *
 * What a pedal says about itself (LeppPedalInfo):
 *   - its key ("fold"), its name on the faceplate, its colour, its category;
 *   - its controls: key, label, range, default, kind (knob / switch / selector) and the selector's position names.
 *     The host draws the pedal from this alone, and stores each control in presets under its key, so a pedal's part of a
 *     preset is just its own keys: "fold_amount=3.0" and so on. Old presets load unchanged.
 *   - which control is its footswitch (on when >= 0.5; for a pedal whose TYPE selector has an "Off" position, that selector).
 *   - the sample rate it NEEDS to sound right (rateNeed): any rate; at least so many Hz (a clipper's harmonics need room);
 *     exactly so many Hz; or N times whatever comes in. A pedal NEVER converts a rate itself: the host's rate unit reads the
 *     need, makes it that pedal's default, lets the player choose otherwise, and the HOST converts in front of the pedal and
 *     back after it (one converter pair for a run of neighbouring pedals at the same rate). The pedal is created at the rate
 *     it is given (create's sampleRate) and simply runs at it.
 *
 * Audio: process(in, out, frames) -- stereo, interleaved (L R L R ...), the same number of frames in and out, at the
 * rate it was created with. in and out may be the same buffer. Never allocate, lock or wait in process: it runs on the
 * audio thread.
 *
 * Extra state that is not a control (a looper's recording, say) can travel in presets as text: saveState / loadState.
 */
#ifndef LEPP_PEDAL_H
#define LEPP_PEDAL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LEPP_PEDAL_API_VERSION 2   /* 2: setKey (the side-chain). A host accepts 1 and 2; it reads setKey only from a version-2 pedal. */

enum LeppControlKind { LEPP_KNOB = 0, LEPP_SWITCH = 1, LEPP_SELECTOR = 2 };
/* What rate a pedal needs (rateNeed): */
enum LeppRateNeed {
    LEPP_RATE_ANY = 0,        /* whatever the host runs at */
    LEPP_RATE_AT_LEAST = 1,   /* value = Hz: the host gives the smallest power-of-two multiple of its rate that reaches it */
    LEPP_RATE_EXACT = 2,      /* value = Hz: the host gives the nearest whole multiple (or whole fraction) of its rate at or above it */
    LEPP_RATE_MULTIPLE = 3    /* value = N: N times whatever comes in */
};

typedef struct LeppControl {
    const char* key;            /* stable, unique, kept in presets: "fold_amount" */
    const char* label;          /* what the faceplate prints: "FOLD" */
    float lo, hi, def;
    int32_t kind;               /* LeppControlKind; the first LEPP_SWITCH is the pedal's footswitch */
    int32_t optionCount;        /* selectors: how many positions */
    const char* const* options; /* selectors: each position's name */
} LeppControl;

typedef struct LeppPedalInfo {
    uint32_t apiVersion;        /* LEPP_PEDAL_API_VERSION */
    const char* key;            /* "fold" */
    const char* name;           /* "FOLD" */
    const char* category;       /* "MATH", "DRIVE", ... (the menu groups by it) */
    uint32_t color;             /* 0xRRGGBB, the body colour */
    int32_t footswitch;         /* the index of the control that switches it on (on when >= 0.5) */
    int32_t controlCount;
    const LeppControl* controls;
} LeppPedalInfo;

typedef struct LeppPedal LeppPedal;   /* the pedal's own state: opaque to the host */

typedef struct LeppPedalFuncs {
    LeppPedal* (*create)(double sampleRate, int32_t maxFrames);   /* allocate everything here */
    void  (*destroy)(LeppPedal*);
    void  (*reset)(LeppPedal*);                                   /* clear tails and history */
    void  (*setControl)(LeppPedal*, int32_t index, float value);
    float (*getControl)(LeppPedal*, int32_t index);
    void  (*setRunning)(LeppPedal*, int32_t running);             /* 1: run even with the footswitch off (the host's on/off crossfade) */
    int32_t (*busy)(LeppPedal*);                                  /* 1: still has sound to let out after being switched off */
    void  (*process)(LeppPedal*, const float* in, float* out, int32_t frames);
    int32_t (*saveState)(LeppPedal*, char* buf, int32_t cap);     /* optional (may be null): returns the length written */
    void  (*loadState)(LeppPedal*, const char* text);             /* optional (may be null) */
    void  (*rateNeed)(const float* controls, int32_t* kind, float* value);   /* the rate it PREFERS (LeppRateNeed): a CONSTANT of the pedal. The host asks
                                                                               once, at load, with controls = NULL; it must not depend on knob values (a knob
                                                                               must never rebuild the pedal mid-note). HQ uses it, ECO half of it, the player's
                                                                               rate unit can override it. */
    float (*readout)(LeppPedal*, int32_t which);                  /* display values (the tuner: 0 Hz, 1 holding); 0 when it has none */
    /* v2, optional (may be null): the SIDE-CHAIN. Called just before process() with the CLEAN guitar (what went into the amp), the same frames
       at the same rate, stereo interleaved; valid for that one process() call only. A pedal that follows the playing (pitch, picks) listens to
       it instead of its own input, so after a high-gain amp it still finds the notes, while its sound is added to the amp's. */
    void  (*setKey)(LeppPedal*, const float* key, int32_t frames);
} LeppPedalFuncs;

/* What every pedal DLL exports. */
typedef int32_t               (*LeppPedalCountFn)(void);
typedef const LeppPedalInfo*  (*LeppPedalInfoFn)(int32_t i);
typedef const LeppPedalFuncs* (*LeppPedalFuncsFn)(int32_t i);

#ifdef __cplusplus
}
#endif
#endif
