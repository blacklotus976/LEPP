// VST3Browse.h
// The "Browse..." glue: a native folder picker (a .vst3 bundle IS a folder
// on Windows) + scan/classify + the actual instrument/effect factory calls.
// Deliberately its own translation unit — it must NOT end up in the same
// .cpp as MaxiEngine.h/maximilian.h (that file has a file-scope
// `using namespace std;` that makes rpcndr.h's `byte` ambiguous against
// std::byte the next time a COM header like this one's <shobjidl.h> gets
// pulled in fresh; see ComponentRegistry.cpp's header comment for the first
// time this bit us).
#pragma once
#include <string>
#include <vector>
#include <memory>
#include "IMusicEngine.h"
#include "ISoundEffect.h"
#include "VST3Loader.h"
#include "ENGINES_PARAMS.h"

namespace ComponentRegistry {

// Opens a native folder picker (Windows: IFileDialog with FOS_PICKFOLDERS),
// starting near the standard VST3 install location. Returns "" if the user
// cancels.
std::string browseForVst3Folder();

struct VST3BrowseResult {
    bool ok = false;
    std::string errorMessage;                          // set when ok == false
    std::vector<LEPP_VST3::PluginClassInfo> matches;    // classes of the requested kind
    std::string modulePath;
};

// Loads+classifies `vst3Path`, filtered to `wantKind`. A module exposing
// classes of the OTHER kind only (e.g. picking an Fx-only plugin while
// browsing for a music engine) comes back ok==false with a clear message —
// the "mismatch, not a crash" contract.
VST3BrowseResult browseAndScanVst3(const std::string& vst3Path, LEPP_VST3::PluginKind wantKind);

// Builds a real, loaded engine/effect from a specific already-scanned class.
// nullptr on failure (also non-crashing — caller surfaces it as a mismatch).
std::unique_ptr<IMusicEngine> createVst3MusicEngine(const std::string& vst3Path, const LEPP_VST3::PluginClassInfo& classInfo);
// sampleRate: the running audio API's rate (the effect is prepared for it).
std::unique_ptr<ISoundEffect> createVst3SoundEffect(const std::string& vst3Path, const LEPP_VST3::PluginClassInfo& classInfo,
                                                    int sampleRate = SAMPLE_RATE);

} // namespace ComponentRegistry
