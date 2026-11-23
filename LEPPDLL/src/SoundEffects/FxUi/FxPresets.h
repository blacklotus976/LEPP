// FxPresets.h -- presets for an effect: one JSON file per preset, in
// %APPDATA%\LEPP\<kind>_presets. Per computer and per user, so everyone keeps
// their own. Used from the UI thread only.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace fxpresets {

inline std::string dir(const std::string& kind) {
    char appdata[MAX_PATH] = {};
    SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appdata);
    const std::filesystem::path d = std::filesystem::path(appdata) / "LEPP" / (kind + "_presets");
    std::error_code ec; std::filesystem::create_directories(d, ec);
    return d.string();
}
inline std::string safeName(std::string n) {
    for (char& c : n) if (std::strchr("\\/:*?\"<>|", c)) c = '_';
    while (!n.empty() && (n.back() == ' ' || n.back() == '.')) n.pop_back();
    return n.substr(0, 46);
}
inline std::vector<std::string> names(const std::string& kind) {
    std::vector<std::string> v;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir(kind), ec))
        if (e.path().extension() == ".json") v.push_back(e.path().stem().string());
    std::sort(v.begin(), v.end(), [](const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) < 0; });
    return v;
}
inline bool store(const std::string& kind, const std::string& raw, const std::map<std::string, std::string>& s, std::string& msg) {
    const std::string name = safeName(raw);
    if (name.empty()) { msg = "Give the preset a name first."; return false; }
    nlohmann::json j = nlohmann::json::object();
    for (const auto& kv : s) j[kv.first] = kv.second;
    std::ofstream f(std::filesystem::path(dir(kind)) / (name + ".json"));
    if (!f) { msg = "Could not write the preset file."; return false; }
    f << j.dump(2);
    msg = "Stored \"" + name + "\".";
    return true;
}
inline bool load(const std::string& kind, const std::string& name, std::map<std::string, std::string>& s, std::string& msg) {
    std::ifstream f(std::filesystem::path(dir(kind)) / (name + ".json"));
    if (!f) { msg = "\"" + name + "\" is not there any more."; return false; }
    try { nlohmann::json j; f >> j; for (auto& el : j.items()) if (el.value().is_string()) s[el.key()] = el.value().get<std::string>(); }
    catch (...) { msg = "\"" + name + "\" could not be read."; return false; }
    msg = "Loaded \"" + name + "\".";
    return true;
}
inline bool remove(const std::string& kind, const std::string& name, std::string& msg) {
    std::error_code ec;
    if (!std::filesystem::remove(std::filesystem::path(dir(kind)) / (name + ".json"), ec)) { msg = "Could not delete \"" + name + "\"."; return false; }
    msg = "Deleted \"" + name + "\".";
    return true;
}

// Export: the current settings to a .json anywhere (to take to another computer).
inline bool exportFile(const std::string& kind, std::map<std::string, std::string> s, std::string& msg) {
    s.erase("frozen");
    char file[MAX_PATH] = {};
    strncpy_s(file, (kind == "eq" ? "Lepp-Eq settings.json" : "Lepp-Amp settings.json"), _TRUNCATE);
    OPENFILENAMEA o{}; o.lStructSize = sizeof(o); o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrFilter = "LEPP settings (*.json)\0*.json\0"; o.lpstrDefExt = "json";
    o.lpstrTitle = "Export these settings"; o.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameA(&o)) { msg = "Export cancelled."; return false; }
    nlohmann::json j = nlohmann::json::object();
    j["lepp_kind"] = kind;                       // so an import can tell an amp file from an EQ file
    for (const auto& kv : s) j[kv.first] = kv.second;
    std::ofstream f(file);
    if (!f) { msg = "Could not write that file."; return false; }
    f << j.dump(2);
    msg = "Exported to " + std::filesystem::path(file).filename().string() + ".";
    return true;
}
// Import: a .json from anywhere; it is also kept in the presets list under its file name.
inline bool importFile(const std::string& kind, std::map<std::string, std::string>& s, std::string& msg) {
    char file[MAX_PATH] = {};
    OPENFILENAMEA o{}; o.lStructSize = sizeof(o); o.lpstrFile = file; o.nMaxFile = MAX_PATH;
    o.lpstrFilter = "LEPP settings (*.json)\0*.json\0"; o.lpstrTitle = "Import settings";
    o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameA(&o)) { msg = "Import cancelled."; return false; }
    try {
        std::ifstream f(file); nlohmann::json j; f >> j;
        if (!j.is_object()) throw 1;
        if (j.contains("lepp_kind") && j["lepp_kind"].is_string() && j["lepp_kind"].get<std::string>() != kind) {
            msg = "That file holds " + j["lepp_kind"].get<std::string>() + " settings, not " + kind + "."; return false;
        }
        for (auto& el : j.items()) if (el.value().is_string() && el.key() != "lepp_kind" && el.key() != "frozen") s[el.key()] = el.value().get<std::string>();
    } catch (...) { msg = "That file could not be read."; return false; }
    if (s.empty()) { msg = "That file has no settings in it."; return false; }
    std::string ignore; store(kind, std::filesystem::path(file).stem().string(), s, ignore);   // kept in the list too
    msg = "Imported " + std::filesystem::path(file).filename().string() + ".";
    return true;
}

} // namespace fxpresets
