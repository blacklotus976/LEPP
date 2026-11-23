// VST3EffectAdapter.h
// Adapts a loaded VST3 "Fx" class onto ISoundEffect — the sound-effect
// chain's "Browse VST3..." entry loads through this, same "vst3_path" +
// "vst3_class_uid" params convention as VST3InstrumentEngine. The hosting
// itself (connection, editor, fault containment) is LEPP_VST3::Plugin.
#pragma once
#include "ISoundEffect.h"
#include "IVisualizable.h"
#include "VST3Plugin.h"
#include "../Recording/RateIsland.h"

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

    // The plugin runs at m_pluginRate. When that is not the chain's rate, a
    // RateIsland converts around it (band-limited, any rate pair, no
    // allocation on the audio thread).
    int m_engineRate = 48000, m_pluginRate = 48000;
    lepp_rec::RateIsland m_island;
public:
    int engineRate() const { return m_engineRate; }
    int pluginRate() const { return m_pluginRate; }
};
