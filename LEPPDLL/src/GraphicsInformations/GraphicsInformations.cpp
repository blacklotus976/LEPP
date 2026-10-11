// GraphicsInformations.cpp
#include "GraphicsInformations.h"
#include <algorithm>
#include <map>

namespace gi {

namespace {
const char* const kBuiltins[] = {
    "Note events (SoundFont / LEPPEW)",
    "Waveform (soundcard / Identity)",
    "Guitar strings (GuitarStringEngine)",
};
std::vector<std::string>& names() {
    static std::vector<std::string> v = {"None", kBuiltins[0], kBuiltins[1], kBuiltins[2]};
    return v;
}
std::map<std::string, ImplFactory>& custom() { static std::map<std::string, ImplFactory> m; return m; }
bool isBuiltin(const std::string& n) {
    for (const char* b : kBuiltins) if (n == b) return true;
    return n == "None";
}
} // namespace

const std::vector<std::string>& implementationNames() { return names(); }

bool registerImplementation(const std::string& name, ImplFactory factory) {
    if (name.empty() || isBuiltin(name) || !factory) return false;
    if (!custom().count(name)) names().push_back(name);
    custom()[name] = std::move(factory);
    return true;
}

void unregisterImplementation(const std::string& name) {
    if (!custom().erase(name)) return;
    names().erase(std::remove(names().begin(), names().end(), name), names().end());
}

std::unique_ptr<IGraphicsInfo> createImplementation(const std::string& name) {
    if (auto it = custom().find(name); it != custom().end()) return it->second();
    if (name == kBuiltins[0]) return std::make_unique<NoteEventsTap>();
    if (name == kBuiltins[1]) return std::make_unique<WaveformTap>();
    if (name == kBuiltins[2]) return std::make_unique<GuitarStringsTap>();
    return nullptr;
}

const char* defaultImplFor(const std::string& engineName) {
    // Names exactly as ComponentRegistry::musicEngineNames() spells them.
    if (engineName == "SoundFontEngine" || engineName == "LEPPEW")
        return "Note events (SoundFont / LEPPEW)";
    if (engineName == "IdentityForwardEngine")
        return "Waveform (soundcard / Identity)";
    if (engineName == "GuitarStringEngine")
        return "Guitar strings (GuitarStringEngine)";
    return nullptr; // Maximilian, DrumEngine, VST3 instruments -- no GraphicsInfo support yet
}

bool implMatchesEngine(const std::string& choice, const std::string& engineName) {
    if (choice.empty() || choice == "None") return false;
    if (custom().count(choice)) return true;   // generic: works on any engine
    const char* def = defaultImplFor(engineName);
    return def && choice == def;
}

TapBundle makeTap(const std::string& implChoice,
                   const std::string& engineName,
                   std::unique_ptr<IMusicEngine> inner) {
    TapBundle out;
    if (!inner || !implMatchesEngine(implChoice, engineName)) return out;

    out.queue = std::make_unique<SpscQueue<TapRecord, 512>>();

    out.impl = createImplementation(implChoice);
    if (!out.impl) {          // unknown, or a DLL that failed to load -- hand the engine back
        out.queue.reset();
        out.rejected = std::move(inner);
        return out;
    }

    out.impl->start(out.queue.get());
    out.tap = std::make_unique<GraphicsWireTap>(std::move(inner), out.queue.get());
    return out;
}

IMusicEngine* unwrap(IMusicEngine* engine) {
    if (auto* tap = dynamic_cast<GraphicsWireTap*>(engine)) return tap->innerEngine();
    return engine;
}

} // namespace gi
