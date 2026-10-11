// VST3Loader.h
// Loads a .vst3 module and classifies each class it exposes as an
// Instrument, an Effect, or Other (note/MIDI effects like arpeggiators, and
// analyzers — see the VST3 category note in [[lepp_daw_control_panel_plan]] —
// fall in Other for now; only Instrument/Effect are wired to an adapter).
// This is the "read if it's truly a music engine VST3 (loadable and all)"
// step: real loading + real classification, no guessing from the filename.
#pragma once
#include "public.sdk/source/vst/hosting/module.h"
#include <string>
#include <vector>
#include <memory>

namespace LEPP_VST3 {

enum class PluginKind { Unknown, Instrument, Effect };

struct PluginClassInfo {
    std::string name;
    VST3::UID uid;
    PluginKind kind;
    std::string subCategories; // raw, for display/debugging
};

struct ScanResult {
    bool loaded = false;
    std::string errorMessage;         // set when loaded == false
    VST3::Hosting::Module::Ptr module; // kept alive by the caller for as long as any instance from it is in use
    std::vector<PluginClassInfo> classes;
};

// Loads `vst3Path` (the .vst3 bundle folder on Windows) and enumerates every
// exposed class. Never throws; a bad/foreign/non-existent path just comes
// back with loaded == false and a human-readable errorMessage — this is the
// "mismatch, not a crash" contract the control panel needs for Browse.
ScanResult scanAndClassify(const std::string& vst3Path);

} // namespace LEPP_VST3
