#include "../DiagLog.h"
// VST3Plugin.cpp -- see VST3Plugin.h.
#include "VST3Plugin.h"
#include "public.sdk/source/vst/utility/memoryibstream.h"
#include <cstring>
#include <iostream>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace LEPP_VST3 {

void Plugin::markFaulted(const char* where) {
    if (!m_faulted.exchange(true))
        std::cerr << "[VST3] '" << m_name << "' crashed in " << where
                  << " -- it is disabled (bypassed/silent) until it is reloaded." << std::endl;
}

bool Plugin::load(const std::string& path, const std::string& uidString, bool instrument,
                  double sampleRate, int maxBlock, std::string& err) {
    unload();
    m_name = path.substr(path.find_last_of("/\\") + 1);

    auto uid = VST3::UID::fromString(uidString);
    if (!uid) { err = "Malformed VST3 class id."; return false; }

    m_module = loadModuleCached(path, err);
    if (!m_module) { if (err.empty()) err = "Not a loadable VST3 module."; return false; }

    bool ok = guarded([&] {
        m_module->getFactory().setHostContext(&hostApplication());
        m_component = m_module->getFactory().createInstance<IComponent>(*uid);
        if (!m_component) return;
        m_componentInitialized = m_component->initialize(&hostApplication()) == kResultOk;
        if (!m_componentInitialized) return;

        m_processor = FUnknownPtr<IAudioProcessor>(m_component);
        if (!m_processor) return;

        // Controller: the same object (single-component) or its own class.
        m_controller = FUnknownPtr<IEditController>(m_component);
        if (!m_controller) {
            TUID cid{};
            if (m_component->getControllerClassId(cid) == kResultOk) {
                m_controller = m_module->getFactory().createInstance<IEditController>(VST3::UID::fromTUID(cid));
                if (m_controller) {
                    m_separateController = true;
                    m_controllerInitialized = m_controller->initialize(&hostApplication()) == kResultOk;
                    if (!m_controllerInitialized) m_controller = nullptr;
                }
            }
        }
        if (m_controller) {
            m_handler = new ComponentHandler();
            m_controller->setComponentHandler(m_handler);
        }

        // Connect the two halves (both ways) and hand the controller the
        // component's state -- what makes two-object plugins work at all.
        if (m_separateController && m_controller) {
            m_componentCP  = FUnknownPtr<IConnectionPoint>(m_component);
            m_controllerCP = FUnknownPtr<IConnectionPoint>(m_controller);
            if (m_componentCP && m_controllerCP) {
                m_componentCP->connect(m_controllerCP);
                m_controllerCP->connect(m_componentCP);
            }
            auto state = owned(new ResizableMemoryIBStream());
            if (m_component->getState(state) == kResultOk) {
                state->rewind();
                m_controller->setComponentState(state);
            }
        }

        // Buses: every output; inputs for effects, event inputs for instruments.
        const int32 nOut = m_component->getBusCount(kAudio, kOutput);
        for (int32 i = 0; i < nOut; ++i) m_component->activateBus(kAudio, kOutput, i, true);
        if (instrument) {
            const int32 nEv = m_component->getBusCount(kEvent, kInput);
            for (int32 i = 0; i < nEv; ++i) m_component->activateBus(kEvent, kInput, i, true);
        } else {
            const int32 nIn = m_component->getBusCount(kAudio, kInput);
            if (nIn > 0) m_component->activateBus(kAudio, kInput, 0, true);   // main input; sidechains stay off
        }

        ProcessSetup setup{};
        setup.processMode = kRealtime;
        setup.symbolicSampleSize = kSample32;
        setup.maxSamplesPerBlock = maxBlock;
        setup.sampleRate = sampleRate;
        { const auto r = m_processor->setupProcessing(setup);
          diagLog("VST3FX", "setupProcessing(" + std::to_string((int)sampleRate) + " Hz, block " + std::to_string(maxBlock) + ") -> " + std::to_string((int)r));
          if (r != kResultOk) return; }
        if (!m_data.prepare(*m_component, maxBlock, kSample32)) return;

        if (m_component->setActive(true) != kResultOk) return;
        m_active = true;
        m_processor->setProcessing(true);   // some plugins return kNotImplemented: fine
        m_loaded = true;
    });

    if (!ok) { err = "The plugin crashed while loading."; m_faulted = true; }
    else if (!m_loaded) {
        err = !m_component            ? "The class could not be created."
            : !m_componentInitialized ? "The plugin failed to initialize."
            : !m_processor            ? "The class has no audio processor (not a playable instrument/effect)."
                                      : "The plugin refused the sample rate / block size.";
    }
    if (!m_loaded) { unload(); return false; }

    m_maxBlock = (size_t)maxBlock;
    m_sampleRate = sampleRate;
    m_context = ProcessContext{};
    m_context.sampleRate = sampleRate;
    m_context.tempo = 120.0;
    m_context.timeSigNumerator = 4;
    m_context.timeSigDenominator = 4;
    m_context.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kTimeSigValid;
    m_data.processContext = &m_context;
    return true;
}

void Plugin::unload() {
    closeEditor();
    m_loaded = false;
    if (m_faulted.load()) {
        // A plugin that crashed may crash again on teardown: leave its objects
        // alive (leak them) rather than calling into it. The module stays
        // loaded anyway (loadModuleCached).
        new IPtr<IComponent>(std::move(m_component));
        new IPtr<IAudioProcessor>(std::move(m_processor));
        new IPtr<IEditController>(std::move(m_controller));
        new IPtr<IConnectionPoint>(std::move(m_componentCP));
        new IPtr<IConnectionPoint>(std::move(m_controllerCP));
        m_handler = nullptr;
    } else {
        guarded([&] {
            if (m_processor && m_active) m_processor->setProcessing(false);
            if (m_component && m_active) m_component->setActive(false);
            m_active = false;
            if (m_componentCP && m_controllerCP) {
                m_componentCP->disconnect(m_controllerCP);
                m_controllerCP->disconnect(m_componentCP);
            }
            m_componentCP = nullptr;
            m_controllerCP = nullptr;
            if (m_controller) m_controller->setComponentHandler(nullptr);
            if (m_separateController && m_controller && m_controllerInitialized) m_controller->terminate();
            m_controller = nullptr;
            if (m_component && m_componentInitialized) m_component->terminate();
            m_processor = nullptr;
            m_component = nullptr;
        });
        if (m_handler) { m_handler->release(); m_handler = nullptr; }
    }
    m_component = nullptr; m_processor = nullptr; m_controller = nullptr;
    m_componentCP = nullptr; m_controllerCP = nullptr;
    m_data.processContext = nullptr;
    m_data.unprepare();
    m_separateController = m_controllerInitialized = m_componentInitialized = m_active = false;
    m_module = nullptr;   // the cache still holds it: no FreeLibrary
}

bool Plugin::processChunk(const float* in, float* out, size_t n, IEventList* events) {
    m_data.numSamples = (int32)n;
    m_data.inputEvents = events;
    m_data.outputEvents = nullptr;
    // carry the editor's knob edits into this block (sample offset 0)
    m_inChanges.clearQueue();
    m_outChanges.clearQueue();
    if (m_handler) {
        m_handler->edits.drain([&](const ParamEditQueue::Edit& e) {
            Steinberg::int32 idx = 0;
            if (Steinberg::Vst::IParamValueQueue* q = m_inChanges.addParameterData(e.id, idx)) {
                Steinberg::int32 pidx = 0;
                q->addPoint(0, e.value, pidx);
            }
        });
    }
    m_data.inputParameterChanges  = &m_inChanges;
    m_data.outputParameterChanges = &m_outChanges;

    // Inputs: the host's signal into the main bus, silence everywhere else.
    for (int32 b = 0; b < m_data.numInputs; ++b) {
        AudioBusBuffers& bus = m_data.inputs[b];
        bus.silenceFlags = 0;
        if (!bus.channelBuffers32) continue;
        for (int32 c = 0; c < bus.numChannels; ++c) {
            float* dst = bus.channelBuffers32[c];
            if (!dst) continue;
            if (b == 0 && in) {
                const int ch = c < 2 ? c : 1;
                for (size_t i = 0; i < n; ++i) dst[i] = in[i * 2 + ch];
            } else {
                std::memset(dst, 0, n * sizeof(float));
            }
        }
    }

    tresult result = kResultFalse;
    if (!guarded([&] { result = m_processor->process(m_data); })) { markFaulted("process()"); return false; }
    m_context.projectTimeSamples += (TSamples)n;
    if (result != kResultOk || m_data.numOutputs < 1 || !m_data.outputs[0].channelBuffers32) return false;

    const AudioBusBuffers& o = m_data.outputs[0];
    const float* L = o.channelBuffers32[0];
    const float* R = o.numChannels > 1 ? o.channelBuffers32[1] : L;
    if (!L || !R) return false;
    for (size_t i = 0; i < n; ++i) { out[i * 2] = L[i]; out[i * 2 + 1] = R[i]; }
    return true;
}

bool Plugin::process(const float* in, float* out, size_t frames, IEventList* events) {
    if (!m_loaded || faulted() || !m_processor || m_maxBlock == 0) return false;
    // Never more than the block size the plugin prepared for: split.
    bool ok = true;
    size_t done = 0;
    while (done < frames) {
        const size_t n = std::min(frames - done, m_maxBlock);
        const bool chunkOk = processChunk(in ? in + done * 2 : nullptr, out + done * 2, n, done == 0 ? events : nullptr);
        if (!chunkOk) {
            ok = false;
            if (faulted()) return false;
            // a single failed chunk: keep the input (effect) / silence (instrument) for it
            if (in) { if (in != out) std::memcpy(out + done * 2, in + done * 2, n * 2 * sizeof(float)); }
            else std::memset(out + done * 2, 0, n * 2 * sizeof(float));
        }
        done += n;
    }
    return ok || !in;   // an effect with a failed chunk already has its input in place
}

void Plugin::restartProcessing() {
    if (!m_loaded || faulted()) return;
    if (!guarded([&] { m_processor->setProcessing(false); m_processor->setProcessing(true); }))
        markFaulted("setProcessing()");
}

bool Plugin::setSampleRate(double sampleRate) {
    if (!m_loaded || faulted()) return false;
    if (sampleRate == m_sampleRate) return true;
    bool ok = false;
    if (!guarded([&] {
            m_processor->setProcessing(false);
            m_component->setActive(false);
            ProcessSetup setup{};
            setup.processMode = kRealtime;
            setup.symbolicSampleSize = kSample32;
            setup.maxSamplesPerBlock = (int32)m_maxBlock;
            setup.sampleRate = sampleRate;
            ok = m_processor->setupProcessing(setup) == kResultOk;
            diagLog("VST3FX", "setSampleRate(" + std::to_string((int)sampleRate) + ") -> " + (ok ? "ok" : "REFUSED"));
            m_component->setActive(true);
            m_processor->setProcessing(true);
        })) { markFaulted("setupProcessing()"); return false; }
    if (ok) { m_sampleRate = sampleRate; m_context.sampleRate = sampleRate; }
    return ok;
}

bool Plugin::openEditor(const std::string& title) {
    if (!m_loaded || faulted() || !m_controller) return false;
    if (m_editor.isOpen()) return true;
    m_view = nullptr;   // a view is single-use: a fresh one per opening
    IPlugView* view = nullptr;
    if (!guarded([&] { view = m_controller->createView(ViewType::kEditor); })) { markFaulted("createView()"); return false; }
    if (!view) return false;
    m_view = owned(view);
    if (!m_editor.open(title, m_view)) { m_view = nullptr; return false; }
    return true;
}

void Plugin::closeEditor() {
    m_editor.close();
    if (!m_editor.isOpen()) {
        if (faulted()) new IPtr<IPlugView>(std::move(m_view));   // don't call into a crashed plugin
        m_view = nullptr;
    }
}

} // namespace LEPP_VST3


namespace LEPP_VST3 {

// ── Persisted state ──────────────────────────────────────────────────────────
bool Plugin::getState(std::string& blob) {
    if (!m_loaded || !m_component) return false;
    blob.clear();
    auto put = [&](IBStream* st, bool ok) {
        auto* ms = static_cast<ResizableMemoryIBStream*>(st);
        const uint32_t n = ok ? (uint32_t)ms->getCursor() : 0u;
        blob.append(reinterpret_cast<const char*>(&n), 4);
        if (n) blob.append(static_cast<const char*>(ms->getData()), n);
    };
    auto comp = owned(new ResizableMemoryIBStream());
    put(comp, m_component->getState(comp) == kResultOk);
    auto ctl = owned(new ResizableMemoryIBStream());
    put(ctl, m_controller && m_controller->getState(ctl) == kResultOk);
    return blob.size() > 8;
}

bool Plugin::setState(const std::string& blob) {
    if (!m_loaded || !m_component || blob.size() < 8) return false;
    size_t pos = 0;
    auto take = [&](IPtr<ResizableMemoryIBStream>& out) {
        if (pos + 4 > blob.size()) return false;
        uint32_t n = 0; std::memcpy(&n, blob.data() + pos, 4); pos += 4;
        if (pos + n > blob.size()) return false;
        out = owned(new ResizableMemoryIBStream(n));
        if (n) { int32 w = 0; out->write(const_cast<char*>(blob.data() + pos), (int32)n, &w); }
        out->rewind();
        pos += n;
        return true;
    };
    IPtr<ResizableMemoryIBStream> comp, ctl;
    if (!take(comp) || !take(ctl)) return false;
    bool ok = comp->getCursor() == 0 && m_component->setState(comp) == kResultOk;
    if (m_controller) {
        comp->rewind();
        m_controller->setComponentState(comp);   // the editor shows the restored values
        ctl->rewind();
        m_controller->setState(ctl);
    }
    return ok;
}

} // namespace LEPP_VST3
