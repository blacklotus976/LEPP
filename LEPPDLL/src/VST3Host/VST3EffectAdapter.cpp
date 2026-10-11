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
    // Rates the plugin is tried at, best first: native, then integer divisions
    // landing on 48k / 44.1k family (192k->96k->48k, 176.4k->88.2k->44.1k).
    std::vector<int> ks;
    if (rate <= 96000) ks.push_back(1);
    for (int k = 2; k <= 8; ++k)
        if (rate % k == 0 && rate / k >= 44100 && rate / k <= 96000) ks.push_back(k);
    if (rate > 96000) ks.push_back(1);   // last resort: native anyway
    bool loaded = false;
    for (int k : ks) {
        // 2048: the largest block any of our audio APIs delivers in one callback
        // (bigger ones are split by LEPP_VST3::Plugin::process).
        if (m_plugin.load(pathIt->second, uidIt->second, /*instrument*/ false, rate / k, 2048, err)) {
            m_k = k; loaded = true; break;
        }
    }
    if (!loaded) {
        std::cerr << "[VST3EffectAdapter] init: " << err << std::endl;
        return false;
    }
    diagLog("VST3FX", pathIt->second + " loaded: engine " + std::to_string(rate) + " Hz, plugin " + std::to_string(rate / m_k) + " Hz (k=" + std::to_string(m_k) + ")");
    if (m_k > 1)
        std::cerr << "[VST3EffectAdapter] engine " << rate << " Hz -> plugin runs at " << rate / m_k << " Hz (x" << m_k << " bridge)" << std::endl;
    m_fifo.assign((size_t)m_k * 2, 0.0f);   // one low-rate frame of priming: never underflows
    // process() grows these with push_back/resize: give them their final
    // capacity here so the audio thread never allocates (2048 = largest block).
    m_loIn.reserve(2048 * 2 + 2);
    m_loOut.reserve(2048 * 2 + 2);
    m_fifo.reserve(2048 * 2 * (size_t)m_k + (size_t)m_k * 2);
    m_fifoHead = 0;
    m_displayName = pathIt->second;
    size_t slash = m_displayName.find_last_of("/\\");
    if (slash != std::string::npos) m_displayName = m_displayName.substr(slash + 1);
    return true;
}

void VST3EffectAdapter::process(float* buffer, size_t frameCount) {
    // In place. On any failure (or a crashed plugin) the buffer keeps its
    // input: the effect is bypassed, never silenced.
    if (m_k == 1) { m_plugin.process(buffer, buffer, frameCount, nullptr); return; }

    // 1) decimate (box average of k frames) into the low-rate block
    m_loIn.clear();
    for (size_t i = 0; i < frameCount; ++i) {
        m_acc[0] += buffer[2 * i]; m_acc[1] += buffer[2 * i + 1];
        if (++m_cnt == m_k) {
            m_loIn.push_back(m_acc[0] / m_k); m_loIn.push_back(m_acc[1] / m_k);
            m_acc[0] = m_acc[1] = 0; m_cnt = 0;
        }
    }
    const size_t lo = m_loIn.size() / 2;
    if (lo) {
        m_loOut.resize(m_loIn.size());
        if (!m_plugin.process(m_loIn.data(), m_loOut.data(), lo, nullptr))
            m_loOut = m_loIn;   // failed/crashed plugin: dry, never silence
        // 2) interpolate each low-rate frame back to k high-rate frames
        if (m_fifoHead) { m_fifo.erase(m_fifo.begin(), m_fifo.begin() + m_fifoHead); m_fifoHead = 0; }
        for (size_t j = 0; j < lo; ++j) {
            const float l = m_loOut[2 * j], r = m_loOut[2 * j + 1];
            for (int t = 1; t <= m_k; ++t) {
                const float a = (float)t / m_k;
                m_fifo.push_back(m_prev[0] + (l - m_prev[0]) * a);
                m_fifo.push_back(m_prev[1] + (r - m_prev[1]) * a);
            }
            m_prev[0] = l; m_prev[1] = r;
        }
    }
    // 3) emit frameCount frames (priming guarantees enough; zeros if ever not)
    for (size_t i = 0; i < frameCount; ++i) {
        if (m_fifoHead + 1 < m_fifo.size()) {
            buffer[2 * i] = m_fifo[m_fifoHead]; buffer[2 * i + 1] = m_fifo[m_fifoHead + 1]; m_fifoHead += 2;
        } else { buffer[2 * i] = buffer[2 * i + 1] = 0.0f; }
    }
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
