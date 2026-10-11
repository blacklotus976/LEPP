// IChannel.h
#pragma once
#include <string>

class IChannel {
public:
    virtual ~IChannel() = default;

    // Number of channels this engine supports (>= 1)
    virtual int getChannelCount() const = 0;

    // Human-readable channel name (for UI)
    virtual std::string getChannelName(int channel) const = 0;

    // Preset management (for SoundFont: MIDI program number; others: unused)
    virtual void setChannelPreset(int channel, int preset) = 0;
    virtual int getChannelPreset(int channel) const = 0;

    // Volume (0..1) and mute
    virtual void setChannelVolume(int channel, float vol) = 0;
    virtual float getChannelVolume(int channel) const = 0;
    virtual void setChannelMute(int channel, bool mute) = 0;
    virtual bool getChannelMute(int channel) const = 0;

    // Optional: pan (-1..1)
    virtual void setChannelPan(int channel, float pan) {}
    virtual float getChannelPan(int channel) const { return 0.0f; }
};