#include <cmath>
#include <algorithm>
#include "VST3EffectAdapter.h"
#include <iostream>
#include "../DiagLog.h"
#include <vector>

VST3EffectAdapter::VST3EffectAdapter() {}

VST3EffectAdapter::~VST3EffectAdapter() {
    destroyScreen();
    m_plugin.unload();
}

bool VST3EffectAdapter::init(const std::map<std::string, std::string>& params, int sampleRate) {
    auto pathIt = params.find("vst3_path");
    auto uidIt = params.find("vst3_class_uid");
    if (pathIt == params.end() || uidIt == params.end()) {
        std::cerr << "[VST3EffectAdapter] init: missing 'vst3_path'/'vst3_class_uid' params." << std::endl;
        return false;
    }
    std::string err;
    const int rate = sampleRate > 0 ? sampleRate : 44100;
    m_engineRate = rate;
    // The rates the plugin is tried at, in order: the one asked for in its
    // settings ("plugin_rate"), the chain's own, then the common ones. A plugin
    // that refuses the chain's rate runs at the first it accepts, inside a
    // RateIsland (any rate pair -- not only whole-number fractions any more).
    std::vector<int> tries;
    { auto it = params.find("plugin_rate"); if (it != params.end()) try { const int r = std::stoi(it->second); if (r >= 8000 && r <= 384000) tries.push_back(r); } catch (...) {} }
    // Above 96 kHz many amp sims load fine but silently bypass themselves
    // ("unsupported sample rate"): there the chain's rate is tried LAST, after
    // whole fractions of it in 44.1-96 kHz (192k -> 96k -> 48k) and the common rates.
    auto add = [&](int r) { if (r >= 8000 && std::find(tries.begin(), tries.end(), r) == tries.end()) tries.push_back(r); };
    if (rate <= 96000) add(rate);
    for (int k = 2; k <= 8; ++k) if (rate % k == 0 && rate / k >= 44100 && rate / k <= 96000) add(rate / k);
    for (int r : { 48000, 44100, 96000, 88200 }) add(r);
    add(rate);
    bool loaded = false;
    for (int r : tries) {
        // 2048: the largest block any of our audio APIs delivers in one callback
        // (bigger ones are split by LEPP_VST3::Plugin::process).
        const int innerMax = (int)std::ceil(2048.0 * r / rate) + 64;
        if (m_plugin.load(pathIt->second, uidIt->second, /*instrument*/ false, r, std::max(2048, innerMax), err)) { m_pluginRate = r; loaded = true; break; }
    }
    if (!loaded) {
        std::cerr << "[VST3EffectAdapter] init: " << err << std::endl;
        return false;
    }
    diagLog("VST3FX", pathIt->second + " loaded: chain " + std::to_string(rate) + " Hz, plugin " + std::to_string(m_pluginRate) + " Hz");
    if (m_pluginRate != rate) {
        m_island.init(rate, m_pluginRate, 2048);
        std::cerr << "[VST3EffectAdapter] chain " << rate << " Hz -> plugin runs at " << m_pluginRate << " Hz (converted in and out)" << std::endl;
    }
    m_displayName = pathIt->second;
    size_t slash = m_displayName.find_last_of("/\\");
    if (slash != std::string::npos) m_displayName = m_displayName.substr(slash + 1);
    return true;
}

void VST3EffectAdapter::process(float* buffer, size_t frameCount) {
    // In place. On any failure (or a crashed plugin) the buffer keeps its
    // input: the effect is bypassed, never silenced.
    if (m_pluginRate == m_engineRate) { m_plugin.process(buffer, buffer, frameCount, nullptr); return; }
    m_island.process(buffer, frameCount, [this](float* b, size_t m) { m_plugin.process(b, b, m, nullptr); });
}

void VST3EffectAdapter::reset() {
    m_plugin.restartProcessing();
}

bool VST3EffectAdapter::createScreen() {
    m_editorShown = m_plugin.openEditor(m_displayName);
    return m_editorShown;
}

void VST3EffectAdapter::destroyScreen() {
    m_plugin.closeEditor();
    m_editorShown = false;
}
