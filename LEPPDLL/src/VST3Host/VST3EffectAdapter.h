// VST3EffectAdapter.h
// Adapts a loaded VST3 "Fx" class onto ISoundEffect — the sound-effect
// chain's "Browse VST3..." entry loads through this, same "vst3_path" +
// "vst3_class_uid" params convention as VST3InstrumentEngine. The hosting
// itself (connection, editor, fault containment) is LEPP_VST3::Plugin.
#pragma once
#include "ISoundEffect.h"
#include "IVisualizable.h"
#include "VST3Plugin.h"

#include <string>
#include <vector>

class VST3EffectAdapter : public ISoundEffect {   // ISoundEffect already IS-A IVisualizable
public:
    VST3EffectAdapter();
    ~VST3EffectAdapter() override;

    // ISoundEffect
    bool init(const std::map<std::string, std::string>& params, int sampleRate) override;
    void process(float* buffer, size_t frameCount) override;
    void reset() override;
    bool saveState(std::string& blob) override { return m_plugin.getState(blob); }
    bool loadState(const std::string& blob) override { return m_plugin.setState(blob); }
    const char* name() const override { return m_displayName.c_str(); }

    // IVisualizable's real init (configuration comes through ISoundEffect::init).
    bool init(const std::map<std::string, std::string>&) override { return true; }

    // The plugin's own editor window can be closed by the user (its X): the
    // screen is visible exactly while that window is open.
    bool isUIVisible() const override {
        return m_editorShown ? m_plugin.editorOpen() : IVisualizable::isUIVisible();
    }

protected:
    bool createScreen() override;
    void destroyScreen() override;

private:
    LEPP_VST3::Plugin m_plugin;
    std::string m_displayName = "vst3-fx";
    bool m_editorShown = false;

    // Rate bridge: above 96 kHz many amp sims refuse to run ("unsupported
    // sample rate" -> self-bypass), so the plugin runs at engineRate / m_k
    // (48k / 44.1k) and is decimated into / interpolated out of. m_k == 1: direct.
    int m_k = 1;
    int m_cnt = 0;                       // high-rate frames accumulated toward one low-rate frame
    float m_acc[2] = {0, 0};
    float m_prev[2] = {0, 0};            // last low-rate output (interpolation start)
    std::vector<float> m_loIn, m_loOut;  // interleaved stereo, low rate
    std::vector<float> m_fifo;           // interleaved stereo, high-rate output queue
    size_t m_fifoHead = 0;
};
