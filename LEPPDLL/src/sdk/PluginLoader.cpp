// PluginLoader.cpp -- see PluginLoader.h / lepp_plugin.h.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "PluginLoader.h"
#include "lepp_plugin.h"
#include "ComponentRegistry.h"
#include "GraphicsInformations.h"

#include <map>
#include <mutex>

namespace lepp::plugins {
namespace {

struct Module {
    HMODULE handle = nullptr;
    lepp_plugin_component_count_fn count = nullptr;
    lepp_plugin_component_kind_fn  kind  = nullptr;
    lepp_plugin_component_name_fn  name  = nullptr;
    lepp_plugin_create_fn          create = nullptr;
};

std::mutex& mtx() { static std::mutex m; return m; }
std::map<std::string, Module>& modules() { static std::map<std::string, Module> m; return m; }
// (kind, displayName) -> componentName, for every DLL-provided entry.
std::map<std::pair<int, std::string>, std::string>& registered() { static std::map<std::pair<int, std::string>, std::string> m; return m; }
std::map<std::pair<int, std::string>, std::string>& loadErrors() { static std::map<std::pair<int, std::string>, std::string> m; return m; }

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string lastWinError() {
    DWORD code = GetLastError();
    char* msg = nullptr;
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, (LPSTR)&msg, 0, nullptr);
    std::string s = msg ? msg : ("error " + std::to_string(code));
    if (msg) LocalFree(msg);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

// Takes mtx() itself and returns a COPY (handle + fn pointers): callers call
// into plugin code WITHOUT holding the lock -- a plugin (lepp.dll itself)
// may call back into this loader. Loaded modules are cached, never freed.
bool openModule(const std::string& path, Module& out, std::string& err) {
    std::lock_guard<std::mutex> lock(mtx());
    if (auto it = modules().find(path); it != modules().end()) { out = it->second; return true; }
    if (GetFileAttributesW(widen(path).c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = "File not found: " + path;
        return false;
    }
    // LOAD_WITH_ALTERED_SEARCH_PATH: the plugin's own dependencies are found
    // next to the plugin, not next to the host exe.
    HMODULE h = LoadLibraryExW(widen(path).c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) { err = "Could not load " + path + ": " + lastWinError(); return false; }
    Module m;
    m.handle = h;
    auto abi = (lepp_plugin_abi_version_fn)GetProcAddress(h, "lepp_plugin_abi_version");
    m.count  = (lepp_plugin_component_count_fn)GetProcAddress(h, "lepp_plugin_component_count");
    m.kind   = (lepp_plugin_component_kind_fn)GetProcAddress(h, "lepp_plugin_component_kind");
    m.name   = (lepp_plugin_component_name_fn)GetProcAddress(h, "lepp_plugin_component_name");
    m.create = (lepp_plugin_create_fn)GetProcAddress(h, "lepp_plugin_create");
    if (!abi || !m.count || !m.kind || !m.name || !m.create) {
        FreeLibrary(h);
        err = "Not a LEPP component DLL (missing lepp_plugin_* exports): " + path;
        return false;
    }
    if (int v = abi(); v != LEPP_PLUGIN_ABI_VERSION) {
        FreeLibrary(h);
        err = "Plugin ABI version " + std::to_string(v) + " is not supported (expected " +
              std::to_string(LEPP_PLUGIN_ABI_VERSION) + "): " + path;
        return false;
    }
    out = modules().emplace(path, m).first->second;
    return true;
}

// Creates component `componentName` of `kind` from `path` as a raw interface
// pointer (void*), recording a load error for `displayName` on failure.
void* createFrom(Kind kind, const std::string& displayName, const std::string& path,
                 const std::string& componentName) {
    std::string err;
    Module m;
    if (openModule(path, m, err)) {
        const size_t n = m.count();
        for (size_t i = 0; i < n; ++i) {
            if (m.kind(i) != (int)kind) continue;
            const char* nm = m.name(i);
            if (nm && componentName == nm) {
                if (void* p = m.create(i)) return p;
                err = "'" + componentName + "' in " + path + " failed to construct.";
                break;
            }
        }
        if (err.empty()) err = "'" + componentName + "' is no longer offered by " + path + ".";
    }
    std::lock_guard<std::mutex> lock(mtx());
    loadErrors()[{(int)kind, displayName}] = err;
    return nullptr;
}

} // namespace

const char* kindName(Kind k) {
    switch (k) {
        case Kind::MusicEngine:      return "Music engine";
        case Kind::AudioAPI:         return "Audio API";
        case Kind::InputHandler:     return "Input handler";
        case Kind::SoundEffect:      return "Sound effect";
        case Kind::TranslationLayer: return "Translation layer";
        case Kind::Game:             return "Game";
        case Kind::GraphicsInfo:     return "GraphicsInfo";
    }
    return "Component";
}

Probe probe(const std::string& dllPath) {
    Probe out;
    Module m;
    if (!openModule(dllPath, m, out.error)) return out;
    const size_t n = m.count();
    for (size_t i = 0; i < n; ++i) {
        int k = m.kind(i);
        const char* nm = m.name(i);
        if (k >= 1 && k <= kLeppKindCount && nm && *nm) out.components.push_back({(Kind)k, nm});
    }
    out.ok = !out.components.empty();
    if (!out.ok) out.error = "The DLL exports no components: " + dllPath;
    return out;
}

std::string registerComponent(Kind kind, const std::string& displayName,
                              const std::string& dllPath, const std::string& componentName) {
    if (displayName.empty()) return "A plugin needs a name.";
    using namespace ComponentRegistry;
    const auto& existing =
        kind == Kind::MusicEngine      ? musicEngineNames() :
        kind == Kind::AudioAPI         ? audioApiNames() :
        kind == Kind::InputHandler     ? inputModeNames() :
        kind == Kind::SoundEffect      ? soundEffectNames() :
        kind == Kind::Game             ? gameNames() :
        kind == Kind::GraphicsInfo     ? gi::implementationNames() : translationLayerNames();
    bool alreadyPlugin;
    {
        std::lock_guard<std::mutex> lock(mtx());
        alreadyPlugin = registered().count({(int)kind, displayName}) > 0;
    }
    for (const auto& n : existing)
        if (n == displayName && !alreadyPlugin)
            return "'" + displayName + "' is already a built-in " + std::string(kindName(kind)) + " name.";

    auto make = [=]() { return createFrom(kind, displayName, dllPath, componentName); };
    switch (kind) {
        case Kind::MusicEngine:      registerMusicEngine(displayName, [make] { return std::unique_ptr<IMusicEngine>(static_cast<IMusicEngine*>(make())); }); break;
        case Kind::AudioAPI:         registerAudioAPI(displayName, [make] { return std::unique_ptr<IAudioAPI>(static_cast<IAudioAPI*>(make())); }); break;
        case Kind::InputHandler:     registerInputHandler(displayName, [make] { return std::unique_ptr<IInputHandler>(static_cast<IInputHandler*>(make())); }); break;
        case Kind::SoundEffect:      registerSoundEffect(displayName, [make] { return std::unique_ptr<ISoundEffect>(static_cast<ISoundEffect*>(make())); }); break;
        case Kind::TranslationLayer: registerTranslationLayer(displayName, [make] { return std::unique_ptr<ITranslationLayer>(static_cast<ITranslationLayer*>(make())); }); break;
        case Kind::Game:             registerGame(displayName, [make] { return std::unique_ptr<IGame>(static_cast<IGame*>(make())); }); break;
        case Kind::GraphicsInfo:
            if (!gi::registerImplementation(displayName, [make] { return std::unique_ptr<IGraphicsInfo>(static_cast<IGraphicsInfo*>(make())); }))
                return "'" + displayName + "' can't be used as a GraphicsInfo name.";
            break;
        default: return "Unknown component kind.";
    }
    std::lock_guard<std::mutex> lock(mtx());
    registered()[{(int)kind, displayName}] = componentName;
    return "";
}

void unregisterComponent(Kind kind, const std::string& displayName) {
    {
        std::lock_guard<std::mutex> lock(mtx());
        if (!registered().erase({(int)kind, displayName})) return;   // never touch built-ins
        loadErrors().erase({(int)kind, displayName});
    }
    using namespace ComponentRegistry;
    switch (kind) {
        case Kind::MusicEngine:      unregisterMusicEngine(displayName); break;
        case Kind::AudioAPI:         unregisterAudioAPI(displayName); break;
        case Kind::InputHandler:     unregisterInputHandler(displayName); break;
        case Kind::SoundEffect:      unregisterSoundEffect(displayName); break;
        case Kind::TranslationLayer: unregisterTranslationLayer(displayName); break;
        case Kind::Game:             unregisterGame(displayName); break;
        case Kind::GraphicsInfo:     gi::unregisterImplementation(displayName); break;
    }
}

std::string componentNameOf(Kind kind, const std::string& displayName) {
    std::lock_guard<std::mutex> lock(mtx());
    auto it = registered().find({(int)kind, displayName});
    return it == registered().end() ? "" : it->second;
}

bool isPlugin(Kind kind, const std::string& displayName) {
    std::lock_guard<std::mutex> lock(mtx());
    return registered().count({(int)kind, displayName}) > 0;
}

std::string takeLoadError(Kind kind, const std::string& displayName) {
    std::lock_guard<std::mutex> lock(mtx());
    auto it = loadErrors().find({(int)kind, displayName});
    if (it == loadErrors().end()) return "";
    std::string e = std::move(it->second);
    loadErrors().erase(it);
    return e;
}

} // namespace lepp::plugins
