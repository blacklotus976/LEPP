// FxUiShared.h
// The wire format between a sound effect inside lepp.dll and its screen, which
// runs as a SEPARATE process (lepp_fxui.exe, raylib). Why a process and not a
// window inside the DLL: raylib owns exactly one window and one global GL
// context per process, and LEPP Control already runs GLFW on its main thread.
// One process per screen means any number of amps/EQs can be open at once, and
// a crashing screen can never take the audio stream with it.
//
// Transport: one named, page-file-backed shared-memory block per open screen.
// No locks. Every field is a naturally aligned 32-bit value (atomic on x86-64):
//   host -> UI : the parameter table (written once before the UI starts), the
//                live values, meters and the EQ response curve (every tick);
//   UI -> host : uiValue[i] then ++uiSeq[i]   (the host applies new seqs),
//                ++tapCount, ++uiAlive (heartbeat).
// The host sets closeRequest when the effect closes the screen; the UI sets
// uiClosed when the user closes the window.
#pragma once
#include <cmath>
#include <cstdint>

namespace fxui {

constexpr uint32_t kMagic   = 0x5546584Cu;   // "LXFU"
constexpr uint32_t kVersion = 1;
constexpr int kMaxParams  = 96;
constexpr int kMaxOptions = 8;
constexpr int kCurvePoints = 256;            // EQ response, log-spaced 20 Hz .. 20 kHz

enum class Kind : uint8_t { Knob = 0, Toggle = 1, Selector = 2 };

struct Param {
    char    name[24];                 // stable key (the init() param name)
    char    label[20];                // what the faceplate prints
    char    group[20];                // faceplate section
    float   lo, hi;
    float   value;                    // host-owned live value
    uint8_t kind;                     // Kind
    uint8_t optionCount;
    uint8_t pad[2];
    char    options[kMaxOptions][12]; // selector labels
};

struct Shared {
    uint32_t magic;
    uint32_t version;
    char     screen[16];              // "amp" | "eq" -- which faceplate to draw
    char     title[64];
    int32_t  paramCount;
    Param    params[kMaxParams];

    volatile int32_t uiSeq[kMaxParams];
    float            uiValue[kMaxParams];

    float    meterIn, meterOut;       // linear peak, 0..~1
    float    sampleRate;
    float    curveDb[kCurvePoints];   // EQ magnitude response (dB), host-computed
    volatile int32_t curveSeq;

    volatile int32_t tapCount;        // UI -> host: tap-tempo presses
    volatile int32_t uiAlive;         // UI heartbeat
    volatile int32_t closeRequest;    // host -> UI: please exit
    volatile int32_t uiClosed;        // UI -> host: the user closed the window
};

inline float curveHz(int i) {         // the frequency of curveDb[i]
    // 20 Hz * 1000^(i/(N-1))  ->  20 Hz .. 20 kHz
    const double t = (double)i / (double)(kCurvePoints - 1);
    return (float)(20.0 * std::pow(1000.0, t));
}

} // namespace fxui
