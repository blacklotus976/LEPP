// VST3Common.h
// Shared plumbing for the VST3 host adapters (VST3InstrumentEngine,
// VST3EffectAdapter): a process-wide IHostApplication, a minimal IPlugFrame
// (resizes our host window to whatever the plugin's editor asks for), a
// minimal IComponentHandler (lets a plugin's own UI move its own knobs; we
// don't do two-way parameter automation in this first pass), and a note-name
// -> MIDI pitch parser matching the "note_C4"/"C4" convention every other
// input path in this codebase already uses (see DrumEngine.cpp's noteToMidi
// for the same algorithm — duplicated here rather than shared because that
// one is a private static in a .cpp we don't want to depend on).
#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/gui/iplugview.h"

#include "public.sdk/source/vst/hosting/module.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <iostream>
#include <map>
#include <mutex>
#include <string>

namespace LEPP_VST3 {

// ── Crash containment for third-party plugin code ───────────────────────
// Runs `f` under a structured-exception handler: an access violation (or any
// other fault) INSIDE a plugin returns false instead of killing the host. The
// caller then treats that plugin as dead (bypassed/silent) and never calls it
// again. This contains the common plugin bugs; it cannot undo heap damage a
// plugin did before faulting -- only out-of-process hosting can.
inline bool sehInvoke(void (*fn)(void*), void* ctx) {
    __try { fn(ctx); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <typename F>
bool guarded(F&& f) {
    using Fn = std::remove_reference_t<F>;
    return sehInvoke([](void* c) { (*static_cast<Fn*>(c))(); }, (void*)&f);
}

// ── Plugin modules stay loaded for the life of the process ──────────────
// Unloading a plugin DLL while its own background threads/timers still run
// (JUCE plugins like Surge XT) crashes the host -- the crash on switching from
// a VST3 engine back to a built-in one. Every DAW keeps modules resident; so do
// we: one Module per path, created once, never freed (not even at exit).
inline VST3::Hosting::Module::Ptr loadModuleCached(const std::string& path, std::string& error) {
    static std::mutex m;
    static auto* cache = new std::map<std::string, VST3::Hosting::Module::Ptr>();   // intentionally leaked
    std::lock_guard<std::mutex> lock(m);
    auto it = cache->find(path);
    if (it != cache->end()) return it->second;
    VST3::Hosting::Module::Ptr mod;
    if (!guarded([&] { mod = VST3::Hosting::Module::create(path, error); })) {
        error = "The plugin crashed while loading.";
        return nullptr;
    }
    if (mod) (*cache)[path] = mod;
    return mod;
}

// One shared host context for every plugin instance in the process — this is
// what plugins call back into for basic app info; VST3 doesn't require more
// than one.
inline Steinberg::Vst::HostApplication& hostApplication() {
    static Steinberg::Vst::HostApplication app;
    return app;
}

inline int noteNameToMidi(const std::string& raw) {
    std::string s = raw;
    if (s.rfind("note_", 0) == 0) s = s.substr(5);
    if (s.empty()) return 60;
    char p = (char)std::toupper((unsigned char)s[0]);
    int pc;
    switch (p) {
        case 'C': pc = 0; break; case 'D': pc = 2; break; case 'E': pc = 4; break;
        case 'F': pc = 5; break; case 'G': pc = 7; break; case 'A': pc = 9; break;
        case 'B': pc = 11; break;
        default: return 60;
    }
    size_t i = 1;
    if (s.size() > i && s[i] == '#') { ++pc; ++i; }
    else if (s.size() > i && s[i] == 'b') { --pc; ++i; }
    int oct = 4;
    try { if (i < s.size()) oct = std::stoi(s.substr(i)); } catch (...) {}
    return (oct + 1) * 12 + pc;
}

// Minimal IPlugFrame: the only thing a host MUST do is honor resizeView() so
// the plugin's own UI-driven resize requests (e.g. a DPI/scale toggle in its
// own editor) actually resize our host window to match.
class PlugFrame : public Steinberg::IPlugFrame {
public:
    explicit PlugFrame(HWND hwnd) : m_hwnd(hwnd) {}

    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID iid, void** obj) override {
        if (memcmp(iid, Steinberg::IPlugFrame::iid, sizeof(Steinberg::TUID)) == 0 ||
            memcmp(iid, Steinberg::FUnknown::iid, sizeof(Steinberg::TUID)) == 0) {
            *obj = this; addRef(); return Steinberg::kResultTrue;
        }
        *obj = nullptr; return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return ++m_refCount; }
    Steinberg::uint32 PLUGIN_API release() override {
        int r = --m_refCount;
        if (r == 0) delete this;
        return (Steinberg::uint32)r;
    }
    Steinberg::tresult PLUGIN_API resizeView(Steinberg::IPlugView* view, Steinberg::ViewRect* newSize) override {
        if (newSize && m_hwnd) {
            RECT r{0, 0, newSize->getWidth(), newSize->getHeight()};
            AdjustWindowRectEx(&r, (DWORD)GetWindowLongPtr(m_hwnd, GWL_STYLE), FALSE, 0);
            SetWindowPos(m_hwnd, nullptr, 0, 0, r.right - r.left, r.bottom - r.top,
                         SWP_NOMOVE | SWP_NOZORDER);
            if (view) view->onSize(newSize);   // the spec: the host confirms the new size
        }
        return Steinberg::kResultTrue;
    }

private:
    HWND m_hwnd;
    std::atomic<int> m_refCount{1};
};

// Parameter edits made in the plugin's OWN editor (its knobs) must reach its
// audio processor: VST3 splits the plugin into a controller (UI) and a
// processor (sound), and it is the HOST's job to carry every performEdit()
// from one to the other inside the next process() call. Without this the
// editor's knobs move but the sound never changes.
// Single producer (the editor thread) / single consumer (the audio thread),
// lock-free, fixed size; a burst beyond the ring keeps the newest value per
// parameter anyway because the latest edit of a knob is what matters.
class ParamEditQueue {
public:
    struct Edit { Steinberg::Vst::ParamID id; Steinberg::Vst::ParamValue value; };
    bool push(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue v) {
        const uint32_t h = m_head.load(std::memory_order_relaxed);
        const uint32_t t = m_tail.load(std::memory_order_acquire);
        if (h - t >= kSize) return false;                 // full: drop (next edit of that knob wins)
        m_ring[h & (kSize - 1)] = { id, v };
        m_head.store(h + 1, std::memory_order_release);
        return true;
    }
    template <class F> void drain(F&& f) {
        uint32_t t = m_tail.load(std::memory_order_relaxed);
        const uint32_t h = m_head.load(std::memory_order_acquire);
        for (; t != h; ++t) f(m_ring[t & (kSize - 1)]);
        m_tail.store(t, std::memory_order_release);
    }
private:
    static constexpr uint32_t kSize = 1024;
    Edit m_ring[kSize] = {};
    std::atomic<uint32_t> m_head{ 0 }, m_tail{ 0 };
};

// IComponentHandler: receives the editor's begin/perform/endEdit and queues
// every performEdit for the processor (see ParamEditQueue).
class ComponentHandler : public Steinberg::Vst::IComponentHandler {
public:
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID iid, void** obj) override {
        if (memcmp(iid, Steinberg::Vst::IComponentHandler::iid, sizeof(Steinberg::TUID)) == 0 ||
            memcmp(iid, Steinberg::FUnknown::iid, sizeof(Steinberg::TUID)) == 0) {
            *obj = this; addRef(); return Steinberg::kResultTrue;
        }
        *obj = nullptr; return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return ++m_refCount; }
    Steinberg::uint32 PLUGIN_API release() override {
        int r = --m_refCount;
        if (r == 0) delete this;
        return (Steinberg::uint32)r;
    }
    Steinberg::tresult PLUGIN_API beginEdit(Steinberg::Vst::ParamID) override { return Steinberg::kResultOk; }
    Steinberg::tresult PLUGIN_API performEdit(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue v) override {
        edits.push(id, v);
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API endEdit(Steinberg::Vst::ParamID) override { return Steinberg::kResultOk; }
    Steinberg::tresult PLUGIN_API restartComponent(Steinberg::int32) override { return Steinberg::kResultOk; }

    ParamEditQueue edits;   // editor -> audio thread

private:
    std::atomic<int> m_refCount{1};
};

} // namespace LEPP_VST3
