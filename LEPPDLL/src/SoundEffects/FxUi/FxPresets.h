// FxPresets.h -- presets for an effect: one JSON file per preset, in
// %APPDATA%\LEPP\<kind>_presets. Per computer and per user, so everyone keeps
// their own. Used from the UI thread only.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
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

} // namespace fxpresets
