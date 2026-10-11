// ControlConfig.h
// LEPP Control's own settings file, lepp_control.json, next to the exe
// (created with defaults the first time it's missing):
//   {
//     "engine_dll_dir": "C:/.../build/Release",       <- where lepp.dll lives
//     "component_dlls": [                              <- "Browse DLL..." entries
//       { "kind": 1, "name": "My Synth", "path": "C:/.../my_synth.dll",
//         "component": "Example Sine" }
//     ]
//     "vst3_plugins": [                                <- "Browse VST3..." picks
//       { "kind": 1, "name": "My Synth", "path": "C:/.../Surge XT.vst3", "class": "Surge XT" }
//     ]
//   }
// vst3 kind: 1 instrument (IMUSICENGINE row), 4 effect (effect slots); name =
// what the user called it (asked once), class = the plugin class in the bundle.
// kind = LeppComponentKind (1 engine, 2 audio API, 3 input, 4 effect, 5 layer,
// 6 game, 7 GraphicsInfo).
// Pure UI-side bookkeeping: the engine DLL never reads this file.
#pragma once
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

struct ComponentDllEntry {
    int kind = 0;
    std::string name;       // what the dropdown shows (chosen by the user once)
    std::string path;       // the DLL
    std::string component;  // the component's own name inside that DLL
};

struct Vst3Entry {
    int kind = 0;           // 1 instrument, 4 effect
    std::string name;       // what the dropdowns show (chosen by the user once)
    std::string path;       // the .vst3 bundle
    std::string cls;        // the plugin class inside the bundle
};

class ControlConfig {
public:
    static ControlConfig& instance() { static ControlConfig c; return c; }

    std::string engineDllDir;
    std::vector<ComponentDllEntry> componentDlls;
    std::vector<Vst3Entry> vst3Plugins;

    // Reads `path`; a missing or unreadable file just leaves the defaults and
    // is (re)written on the next save().
    void load(const std::string& path) {
        m_path = path;
        std::ifstream f(path);
        if (!f.is_open()) { save(); return; }
        try {
            nlohmann::json j; f >> j;
            engineDllDir = j.value("engine_dll_dir", engineDllDir);
            componentDlls.clear();
            if (j.contains("component_dlls") && j["component_dlls"].is_array()) {
                for (const auto& e : j["component_dlls"]) {
                    ComponentDllEntry c;
                    c.kind = e.value("kind", 0);
                    c.name = e.value("name", "");
                    c.path = e.value("path", "");
                    c.component = e.value("component", "");
                    if (c.kind >= 1 && c.kind <= 7 && !c.name.empty() && !c.path.empty() && !c.component.empty())
                        componentDlls.push_back(std::move(c));
                }
            }
            vst3Plugins.clear();
            if (j.contains("vst3_plugins") && j["vst3_plugins"].is_array()) {
                for (const auto& e : j["vst3_plugins"]) {
                    Vst3Entry v;
                    v.kind = e.value("kind", 0);
                    v.name = e.value("name", "");
                    v.path = e.value("path", "");
                    v.cls  = e.value("class", v.name);
                    if ((v.kind == 1 || v.kind == 4) && !v.name.empty() && !v.path.empty() && !v.cls.empty())
                        vst3Plugins.push_back(std::move(v));
                }
            }
        } catch (...) { /* malformed -> defaults; rewritten on next save() */ }
    }

    bool save() const {
        if (m_path.empty()) return false;
        nlohmann::json j;
        j["engine_dll_dir"] = engineDllDir;
        j["component_dlls"] = nlohmann::json::array();
        for (const auto& c : componentDlls)
            j["component_dlls"].push_back({{"kind", c.kind}, {"name", c.name}, {"path", c.path}, {"component", c.component}});
        j["vst3_plugins"] = nlohmann::json::array();
        for (const auto& v : vst3Plugins)
            j["vst3_plugins"].push_back({{"kind", v.kind}, {"name", v.name}, {"path", v.path}, {"class", v.cls}});
        std::ofstream f(m_path, std::ios::trunc);
        if (!f.is_open()) return false;
        f << j.dump(2) << "\n";
        return true;
    }

    void addComponentDll(ComponentDllEntry e) {
        removeComponentDll(e.kind, e.name);
        componentDlls.push_back(std::move(e));
        save();
    }

    void removeComponentDll(int kind, const std::string& name) {
        componentDlls.erase(std::remove_if(componentDlls.begin(), componentDlls.end(),
            [&](const ComponentDllEntry& c) { return c.kind == kind && c.name == name; }), componentDlls.end());
        save();
    }

    void addVst3(Vst3Entry e) {
        removeVst3(e.kind, e.name);
        vst3Plugins.push_back(std::move(e));
        save();
    }

    void removeVst3(int kind, const std::string& name) {
        vst3Plugins.erase(std::remove_if(vst3Plugins.begin(), vst3Plugins.end(),
            [&](const Vst3Entry& v) { return v.kind == kind && v.name == name; }), vst3Plugins.end());
        save();
    }

    const Vst3Entry* findVst3(int kind, const std::string& name) const {
        for (const auto& v : vst3Plugins) if (v.kind == kind && v.name == name) return &v;
        return nullptr;
    }

    const std::string& path() const { return m_path; }

private:
    std::string m_path;
};
