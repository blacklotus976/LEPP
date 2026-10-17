// VST3Plugin.h
// ONE hosted VST3 plugin instance -- the hosting core shared by
// VST3InstrumentEngine and VST3EffectAdapter, done the way the VST3 spec asks:
//
//  - component + controller are CONNECTED (IConnectionPoint, both ways) and
//    the controller gets the component's state. Most plugins are two objects;
//    without the connection their editor never learns the sample rate ("GK
//    Amplification: Unsupported sample rate, the plugin is bypassed") or can't
//    find its processor and refuses to open (Surge XT showed no editor).
//  - the editor opens on the host's UI thread (VST3EditorWindow.h).
//  - modules are never unloaded (VST3Common.h: loadModuleCached).
//  - every call into plugin code is fault-guarded: a plugin that crashes is
//    marked faulted and never called again -- the effect is bypassed / the
//    instrument goes silent, and the host keeps running.
//
// Threads: load/unload/editor on the UI thread; process() on the audio thread
// (the bridge guarantees it is never called during load/unload).
#pragma once
#include "VST3Common.h"
#include "VST3EditorWindow.h"

#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/processdata.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"

#include <atomic>
#include <string>

namespace LEPP_VST3 {

class Plugin {
public:
    Plugin() = default;
    ~Plugin() { unload(); }
    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;

    // Creates, connects, prepares and activates class `uid` of the bundle at
    // `path`. false = not usable (reason in `err`), nothing left half-loaded.
    bool load(const std::string& path, const std::string& uidString, bool instrument,
              double sampleRate, int maxBlock, std::string& err);
    void unload();

    // Interleaved stereo. `in` may be null (instrument) and may alias `out`
    // (insert effect). `events` (nullable) go with the first chunk. false =
    // nothing usable was produced (failed, faulted, or not loaded): the
    // caller bypasses (effect) or outputs silence (instrument).
    bool process(const float* in, float* out, size_t frames, Steinberg::Vst::IEventList* events);

    bool openEditor(const std::string& title);   // false = no native editor
    void closeEditor();
    bool editorOpen() const { return m_editor.isOpen(); }

    void restartProcessing();
    // The plugin's complete state (what a DAW stores in a project):
    // [u32 len][component state][u32 len][controller state]. UI thread.
    bool getState(std::string& blob);
    bool setState(const std::string& blob);
    // Re-prepares for a new sample rate (deactivate -> setupProcessing ->
    // activate). UI thread, while the plugin is not being processed.
    bool setSampleRate(double sampleRate);
    double sampleRate() const { return m_sampleRate; }
    bool loaded()  const { return m_loaded; }
    bool faulted() const { return m_faulted.load(std::memory_order_relaxed); }

private:
    bool processChunk(const float* in, float* out, size_t n, Steinberg::Vst::IEventList* events);
    void markFaulted(const char* where);

    VST3::Hosting::Module::Ptr m_module;
    Steinberg::IPtr<Steinberg::Vst::IComponent>       m_component;
    Steinberg::IPtr<Steinberg::Vst::IAudioProcessor>  m_processor;
    Steinberg::IPtr<Steinberg::Vst::IEditController>  m_controller;
    Steinberg::IPtr<Steinberg::Vst::IConnectionPoint> m_componentCP, m_controllerCP;
    Steinberg::IPtr<Steinberg::IPlugView>             m_view;
    ComponentHandler* m_handler = nullptr;   // owns itself via refcount
    bool m_separateController = false;
    bool m_controllerInitialized = false;
    bool m_componentInitialized = false;
    bool m_active = false;

    EditorWindow m_editor;

    Steinberg::Vst::HostProcessData m_data;
    // editor knob edits -> processor (inputs), processor -> host (outputs, e.g.
    // meters; some plugins refuse a null pointer). Preallocated: no audio-thread allocation.
    Steinberg::Vst::ParameterChanges m_inChanges{ 64 }, m_outChanges{ 64 };
    Steinberg::Vst::ProcessContext  m_context{};
    size_t m_maxBlock = 0;
    double m_sampleRate = 0.0;
    bool m_loaded = false;
    std::atomic<bool> m_faulted{false};
    std::string m_name;
};

} // namespace LEPP_VST3
