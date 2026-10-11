// VST3InstrumentEngine.h
// Adapts a loaded VST3 instrument class onto IMusicEngine. Selected via the
// control panel's IMUSICENGINE "Browse..." entry (see ComponentRegistry) —
// the panel calls scanAndClassify() itself to pick which class to load, then
// hands this engine "vst3_path" + "vst3_class_uid" through the normal
// init(params) path (the same string-map convention every built-in engine
// already uses for its own config, e.g. SoundFontEngine's "sf2_file").
#pragma once
#include "IMusicEngine.h"
#include "VST3Plugin.h"
#include "VST3Loader.h"
#include "public.sdk/source/vst/hosting/eventlist.h"

#include <memory>
#include <mutex>
#include <vector>

class VST3InstrumentEngine : public IMusicEngine {
public:
    VST3InstrumentEngine();
    ~VST3InstrumentEngine() override;

    // ── IVisualizable's real init — reads "vst3_path" + "vst3_class_uid"
    //    (hex string) from params and does the actual VST3 load/activate.
    bool init(const std::map<std::string, std::string>& params) override;

    // ── IMusicEngine ─────────────────────────────────────────────────────
    bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote) override;
    void noteOff(const std::string& noteName) override;
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> timeToNextNote = std::nullopt,
                const std::any& extra = {}) override;
    void noteOff(const std::string& noteName, int channel, const std::any& extra = {}) override;

    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override;
    void shutdown() override;

    // ── IChannel (single-channel: this hosts one plugin instance) ──────────
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return m_displayName; }
    void setChannelPreset(int, int) override {}
    int getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float vol) override { m_volume = vol; }
    float getChannelVolume(int) const override { return m_volume; }
    void setChannelMute(int, bool mute) override { m_muted = mute; }
    bool getChannelMute(int) const override { return m_muted; }

    // The plugin's own editor window can be closed by the user (its X).
    bool isUIVisible() const override {
        return m_editorShown ? m_plugin.editorOpen() : IVisualizable::isUIVisible();
    }

protected:
    bool createScreen() override;
    void destroyScreen() override;

private:
    void queueNoteEvent(int pitch, float velocity, bool isOn);

    LEPP_VST3::Plugin m_plugin;
    bool m_editorShown = false;
    std::mutex m_eventMutex;
    std::vector<Steinberg::Vst::Event> m_pendingEvents;
    Steinberg::Vst::EventList m_inputEvents{512};   // reused per block (audio thread only)

    std::string m_displayName = "(none)";
    bool m_loaded = false;
    float m_volume = 1.0f;
    bool m_muted = false;
};
