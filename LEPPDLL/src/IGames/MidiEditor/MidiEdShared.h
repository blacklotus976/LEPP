// MidiEdShared.h
// The link between the MIDI editor window (lepp_midieditor.exe, raylib, its own
// process) and the engines (MidiEditorGame inside lepp.dll). One named shared
// memory block per open editor; no locks.
//   editor -> host : a ring of notes (a named event wakes the host at once), a ring
//                    of commands the host runs on its main thread.
//   host -> editor : what can be played: every engine group, its channels, its
//                    status, and the names of the engines that can be loaded.
// A crash of the window can never take the audio stream with it.
#pragma once
#include <cstdint>

namespace medlink {

constexpr uint32_t kMagic = 0x4C44454Du;   // "MEDL"
constexpr uint32_t kVersion = 1;
constexpr int kNoteSlots = 16384;          // power of two
constexpr int kCmdSlots = 512;             // power of two
constexpr int kMaxRoutes = 32;
constexpr int kMaxEngines = 32;

struct NoteMsg { int32_t group; int16_t channel; int16_t pitch; float vel; };   // vel <= 0: note off

enum CmdKind : int32_t {
    SetPreset = 1,      // a group, b channel, c preset
    SetVolume,          // a group, b channel, f 0..1
    AddGroup,           // text engine, c token (see lastAddedToken)
    SetGroupEngine,     // a group, text engine
    RenderJob,          // jobPath in the shared block
    ShowEngineScreen,   // a group
};
struct Cmd { int32_t kind, a, b, c; float f; char text[48]; };

struct Route {
    int32_t group;      // 0 = the main engine
    int32_t channels;   // how many channels this engine has
    char engine[48];
    char status[96];    // e.g. "no soundfont loaded"
    int32_t maxRate;    // the most this engine can run at; 0 = no limit
    int32_t fixedRate;  // the only rate it plays in tune at; 0 = it follows
};

struct Shared {
    uint32_t magic, version;
    char eventName[64];
    char startProject[512];         // an older project to open instead of the autosave ("" = none)

    volatile int32_t noteWrite, noteRead;
    NoteMsg notes[kNoteSlots];

    volatile int32_t cmdWrite, cmdRead;
    Cmd cmds[kCmdSlots];

    volatile int32_t routeSeq;      // host: ++ after the table below changed
    int32_t routeCount;
    Route routes[kMaxRoutes];
    int32_t engineCount;
    char engines[kMaxEngines][48];
    int32_t lastAddedGroup;
    volatile int32_t lastAddedToken;

    char jobPath[512];
    volatile int32_t renderState;   // 0 idle, 1 running, 2 done, 3 failed
    volatile int32_t renderCancel;
    volatile float renderProgress;
    char renderError[256];
    volatile int32_t closeRequest;  // host -> editor: save and exit
    volatile int32_t asking;        // editor -> host: waiting for the user to save or not
    volatile int32_t declined;      // editor -> host: the user chose to keep working
    volatile int32_t uiClosed;      // editor -> host: the user closed the window
    volatile int32_t switchRequest; // editor -> host: ++ = go to the classic screen
    volatile int32_t uiAlive;
};

} // namespace medlink
