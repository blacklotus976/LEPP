// AudioApiSettingsStore.h
// Settings chosen on an audio API's settings screen, layered on top of
// apiconfig.json by ComponentRegistry::defaultParamsFor() and persisted in
// %APPDATA%\LEPP\audio_api_settings.json (apiconfig.json is never rewritten).
// Plus the APPLY handshake: a screen asks, the Runtime rebuilds the API on the
// host thread (flushPendingDestroy, once per frame) -- never on the screen's
// own thread, which belongs to the API being replaced.
// Header-only so both the engine core (the screens) and the SDK layer (the
// registry / Runtime) use the one store without a link dependency.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <nlohmann/json.hpp>
#include <atomic>
#include <fstream>
#include <map>
#include <mutex>
#include <string>

namespace AudioApiSettings {

namespace detail {
inline std::mutex& mtx() { static std::mutex m; return m; }
inline nlohmann::json& store() { static nlohmann::json j = nlohmann::json::object(); return j; }
inline std::string file() {
    char appdata[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appdata))) return {};
    std::string dir = std::string(appdata) + "\\LEPP";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\audio_api_settings.json";
}
inline void loadOnce() {   // caller holds mtx()
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    std::ifstream f(file());
    if (!f.is_open()) return;
    try { nlohmann::json j; f >> j; if (j.is_object()) store() = j; } catch (...) {}
}
inline void save() {       // caller holds mtx()
    std::ofstream f(file(), std::ios::trunc);
    if (f.is_open()) f << store().dump(2);
}
inline std::atomic<bool>& reapply() { static std::atomic<bool> b{false}; return b; }
inline std::mutex& statusMtx() { static std::mutex m; return m; }
inline std::string& status() { static std::string s; return s; }
} // namespace detail

inline void set(const std::string& category, const std::string& name, const std::string& key, const std::string& value) {
    std::lock_guard<std::mutex> lk(detail::mtx());
    detail::loadOnce();
    detail::store()[category][name][key] = value;
    detail::save();
}
inline void clear(const std::string& category, const std::string& name) {
    std::lock_guard<std::mutex> lk(detail::mtx());
    detail::loadOnce();
    if (detail::store().contains(category)) detail::store()[category].erase(name);
    detail::save();
}
inline void applyTo(const std::string& category, const std::string& name, std::map<std::string, std::string>& params) {
    std::lock_guard<std::mutex> lk(detail::mtx());
    detail::loadOnce();
    const auto& s = detail::store();
    if (!s.contains(category) || !s[category].contains(name)) return;
    for (auto& el : s[category][name].items())
        params[el.key()] = el.value().is_string() ? el.value().get<std::string>() : el.value().dump();
}

inline void requestReapply() { detail::reapply().store(true); }
inline bool takeReapply() { return detail::reapply().exchange(false); }
inline void setStatus(const std::string& m) { std::lock_guard<std::mutex> lk(detail::statusMtx()); detail::status() = m; }
inline std::string statusText() { std::lock_guard<std::mutex> lk(detail::statusMtx()); return detail::status(); }

} // namespace AudioApiSettings
