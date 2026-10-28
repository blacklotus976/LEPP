// GraphicsWireTap.h
// A DECORATOR around any IMusicEngine -- zero edits to the wrapped engine.
// This is the ONLY class in the GraphicsInfo system that knows IMusicEngine's
// shape. It sits in the engine slot (same position the old
// GraphicsInformationsWrapper used to) and forwards every call to the real
// inner engine IMMEDIATELY -- sound is never delayed, never blocked -- and
// for note/render calls it ALSO copies the call's arguments into a
// TapRecord and does a non-blocking push onto the graphics queue (dropped
// silently if the queue's momentarily full -- never blocks the caller).
// That queue is drained by an IGraphicsInfo implementation's own worker
// thread (see IGraphicsInfo.h), never on this call's thread -- "wire tap,
// not in the pipeline": this taps the signature call and forwards a COPY to
// the graphics thread, exactly like tapping a phone line.
//
// Selected via the GRAPHICSINFO row in the control panel (dropdown + on/off
// + max-KB + max-seconds, right after TRANSLATION LAYER). gi::makeTap()
// (see GraphicsInformations.h) is the one call site that builds one of
// these together with its matching IGraphicsInfo implementation and queue.
#pragma once
#include "IMusicEngine.h"
#include "TapRecord.h"
#include "SpscQueue.h"
#include <cstring>
#include <memory>
#include <optional>
#include <string>

class GraphicsWireTap final : public IMusicEngine {
public:
    GraphicsWireTap(std::unique_ptr<IMusicEngine> inner, SpscQueue<TapRecord, 512>* queue)
        : m_inner(std::move(inner)), m_queue(queue) {}

    IMusicEngine* innerEngine() const { return m_inner.get(); }

    // ── IVisualizable ─────────────────────────────────────────────────────
    bool init(const std::map<std::string, std::string>& params) override { return m_inner->init(params); }
    void showUI() override { m_inner->showUI(); }
    void hideUI() override { m_inner->hideUI(); }
    void toggleUI() override { m_inner->toggleUI(); }
    bool isUIVisible() const override { return m_inner->isUIVisible(); }
    void showChannelUI() override { m_inner->showChannelUI(); }
    void hideChannelUI() override { m_inner->hideChannelUI(); }
    void toggleChannelUI() override { m_inner->toggleChannelUI(); }
    bool isChannelUIVisible() const override { return m_inner->isChannelUIVisible(); }

    // ── IChannel ───────────────────────────────────────────────────────
    int getChannelCount() const override { return m_inner->getChannelCount(); }
    std::string getChannelName(int channel) const override { return m_inner->getChannelName(channel); }
    void setChannelPreset(int channel, int preset) override { m_inner->setChannelPreset(channel, preset); }
    int getChannelPreset(int channel) const override { return m_inner->getChannelPreset(channel); }
    void setChannelVolume(int channel, float vol) override { m_inner->setChannelVolume(channel, vol); }
    float getChannelVolume(int channel) const override { return m_inner->getChannelVolume(channel); }
    void setChannelMute(int channel, bool mute) override { m_inner->setChannelMute(channel, mute); }
    bool getChannelMute(int channel) const override { return m_inner->getChannelMute(channel); }
    void setChannelPan(int channel, float pan) override { m_inner->setChannelPan(channel, pan); }
    float getChannelPan(int channel) const override { return m_inner->getChannelPan(channel); }

    // ── Playback (tap a copy, then forward -- forward NEVER waits on the tap) ─
    bool noteOn(const std::string& noteName, std::optional<double> t) override {
        tapNote(noteName, true, 1.0f, 0);
        return m_inner->noteOn(noteName, t);
    }
    void noteOff(const std::string& noteName) override {
        tapNote(noteName, false, 0.0f, 0);
        m_inner->noteOff(noteName);
    }
    bool noteOn(const std::string& noteName, std::optional<double> t, const std::any& extra) override {
        tapNote(noteName, true, 1.0f, 0);
        return m_inner->noteOn(noteName, t, extra);
    }
    void noteOff(const std::string& noteName, const std::any& extra) override {
        tapNote(noteName, false, 0.0f, 0);
        m_inner->noteOff(noteName, extra);
    }
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> t = std::nullopt, const std::any& extra = {}) override {
        tapNote(noteName, true, velocity, channel);
        return m_inner->noteOn(noteName, velocity, channel, t, extra);
    }
    void noteOff(const std::string& noteName, int channel, const std::any& extra = {}) override {
        tapNote(noteName, false, 0.0f, channel);
        m_inner->noteOff(noteName, channel, extra);
    }

    // ── DSP (forward, then tap a trimmed copy of the ACTUAL rendered output) ─
    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override {
        m_inner->renderBuffer(outputBuffer, frameCount, globalSampleCounter);
        if (!m_queue) return;
        TapRecord r;
        size_t n = frameCount < 128 ? frameCount : 128;
        r.n4 = static_cast<uint32_t>(n);
        for (size_t i = 0; i < n; ++i) r.buf[i] = outputBuffer[i * 2]; // interleaved stereo -> L channel preview
        r.u5 = static_cast<uint64_t>(globalSampleCounter);
        m_queue->push(r);
    }
    bool canRenderChannels() const override { return m_inner->canRenderChannels(); }
    bool renderChannels(float* const* outs, int n, size_t frameCount, long long globalSampleCounter) override {
        if (!m_inner->renderChannels(outs, n, frameCount, globalSampleCounter)) return false;
        if (m_queue && n > 0) {   // preview: the channels summed, left side
            TapRecord r;
            const size_t k = frameCount < 128 ? frameCount : 128;
            r.n4 = static_cast<uint32_t>(k);
            for (size_t i = 0; i < k; ++i) { float s = 0; for (int c = 0; c < n; ++c) s += outs[c][i * 2]; r.buf[i] = s; }
            r.u5 = static_cast<uint64_t>(globalSampleCounter);
            m_queue->push(r);
        }
        return true;
    }
    void shutdown() override { m_inner->shutdown(); }

    void pause() override { m_inner->pause(); }
    void resume() override { m_inner->resume(); }
    bool isPaused() const override { return m_inner->isPaused(); }
    bool renderChannel(int channel, float* outputBuffer, size_t frameCount) override {
        return m_inner->renderChannel(channel, outputBuffer, frameCount);
    }

protected:
    bool createScreen() override { return false; } // showUI()/hideUI() overridden above -- never reached
    void destroyScreen() override {}

private:
    void tapNote(const std::string& noteName, bool isOn, float velocity, int channel) {
        if (!m_queue) return;
        TapRecord r;
        std::strncpy(r.s0, noteName.c_str(), sizeof(r.s0) - 1);
        r.f1 = velocity;
        r.i2 = channel;
        r.i3 = isOn ? 1 : 0;
        m_queue->push(r); // non-blocking; drops silently if the graphics thread fell behind
    }

    std::unique_ptr<IMusicEngine>  m_inner;
    SpscQueue<TapRecord, 512>*     m_queue = nullptr; // not owned -- ControlPanel owns it
};
