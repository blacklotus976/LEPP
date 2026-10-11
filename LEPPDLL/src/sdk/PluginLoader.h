// PluginLoader.h
// Host side of lepp_plugin.h: open a component DLL, list what it offers, and
// register any of its components into ComponentRegistry under a display name
// of the host's choosing -- after which it is selectable exactly like a
// built-in (every dropdown, lepp::Runtime::setXxx(), the C ABI).
//
// Registration is LAZY: the DLL is only loaded when the component is first
// created. A DLL that has moved/vanished makes that create return nullptr
// (the normal "unknown component" path every caller already handles) and
// leaves a readable reason in takeLoadError(), so a host can tell the user
// and forget the entry. Loaded DLLs stay loaded for the life of the process
// (components created from them may still be alive).
#pragma once
#include <string>
#include <vector>


namespace lepp::plugins {

constexpr int kLeppKindCount = 7;   // valid kinds are 1..kLeppKindCount

enum class Kind : int {   // == LeppComponentKind in lepp_plugin.h
    MusicEngine = 1, AudioAPI = 2, InputHandler = 3, SoundEffect = 4, TranslationLayer = 5,
    Game = 6, GraphicsInfo = 7
};
const char* kindName(Kind k);

struct Component { Kind kind; std::string name; };
struct Probe {
    bool ok = false;
    std::string error;                 // set when !ok
    std::vector<Component> components; // everything the DLL offers
};

// Loads `dllPath` and lists its components. Not a plugin -> ok=false + reason.
Probe probe(const std::string& dllPath);

// Registers component `componentName` of `dllPath` as `displayName`.
// Empty return = success. Does not load the DLL (see header comment).
std::string registerComponent(Kind kind, const std::string& displayName,
                              const std::string& dllPath, const std::string& componentName);

// Removes a registered plugin entry (built-ins are never touched).
void unregisterComponent(Kind kind, const std::string& displayName);

bool isPlugin(Kind kind, const std::string& displayName);

// The component's own name inside its DLL (e.g. "SoundFontEngine" for an
// entry the user named "My Piano"), or "" if `displayName` isn't a plugin.
// Used to fall back to that component's apiconfig.json params.
std::string componentNameOf(Kind kind, const std::string& displayName);

// Non-empty (once) if the last create of `displayName` failed because its
// DLL/component could not be loaded -- e.g. the file was moved or deleted.
std::string takeLoadError(Kind kind, const std::string& displayName);

} // namespace lepp::plugins
