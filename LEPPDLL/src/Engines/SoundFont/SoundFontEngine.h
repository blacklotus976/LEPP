#pragma once

#include "IMusicEngine.h"
#include "Config.h"
#include "ENGINES_PARAMS.h"
#include "tsf.h"
int tsf_preset_bank_program(const tsf* f, int i, int* bank, int* program);   // tsf_impl.cpp
#include <fstream>
#include "RtLog.h"
#include "FxPanel.h"
#include <string>
#include <mutex>
#include <atomic>
#include <filesystem>
#include <iostream>
#include <cctype>
#include <cmath>
#include <unordered_set>
#include <array>
#include <vector>
#include <algorithm>


// Dear ImGui & GLFW
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>
#include <commdlg.h>

class SoundFontEngine : public IMusicEngine {
private:
    tsf* synth = nullptr;
    std::recursive_mutex engineMutex;
    int m_outputRate = SAMPLE_RATE;
    // Keys and most MIDI arrive on channel 1. They play the channel chosen on the
    // screen, and a note always ends on the channel it started on.
    std::atomic<int> m_playChannel{0};
    int m_noteChannel[128] = {};

    bool reloadSoundFont(const std::string& newPath);
    
    void applyChannelSettings(int channel);   // pushes the stored channel params to TSF
    
    
    // MIDI note NUMBERS, not raw filename strings — deliberately, so it
    // doesn't matter which naming convention a caller used ("note_C4" or
    // "note_60"); both get parsed to the same underlying pitch via
    // parseNoteToMidi() and checked against the same set. A raw-string
    // set here (the original design) meant the validity check was
    // secretly a NAMING-CONVENTION check, not a pitch-range check — which
    // is exactly what silently killed every note from the keyboard-hook
    // input path (it sends "note_60"-style names; the .wav files on disk
    // are named "note_C4"-style; the two literal strings never matched).
    std::unordered_set<int> validNotes;
    std::string m_currentSf2Path;
    int m_selectedChannel = 0;    // 0‑based index of the channel currently shown in the detail panel
    
    // --- Dynamic Parameters ---
    int activePreset = 0;     
    float masterVolume = 1.0f; 
    float defaultVelocity = 0.85f; // Pulled from JSON
    int maxVoices = 256;           // CPU limits
    float globalTuning = 0.0f;     // Semitone shift
    float pan = 0.5f;              // 0.5 is Center

    // --- Pedal Tracking ---
    bool pedalSoft = false;
    float softVolumeDrop = 0.6f;
    float smoothedVolumeMult = 1.0f; // Anti-click smoother for the soft pedal



    int parseNoteToMidi(const std::string& noteName) {
        std::string name = noteName;
        if (name.rfind("note_", 0) == 0) name = name.substr(5);
        // if (name.empty()) return 60;
        if (name.empty()) return -1;
        // Real bug, not hypothetical: ControlPanel::wireInputToApi()'s
        // plain keyboard-hook path sends names like "note_60" (a raw MIDI
        // note NUMBER, not a letter name) — every other path in this
        // codebase (MidiEditorGame, DrumEngine, GuitarStringEngine, ...)
        // sends letter names like "note_C4". This function used to fall
        // straight to the `default: return 60` case below for ANY numeric
        // name, meaning literally every keyboard-hook note decoded as
        // MIDI 60 (middle C) regardless of which key was actually pressed
        // — on top of validNotes rejecting it outright before even
        // reaching here (see validNotes below, now MIDI-number-based
        // specifically to stop mattering which format a caller uses).
        // if (std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isdigit(c); })) {
        //     try { return std::clamp(std::stoi(name), 0, 127); } catch (...) { return 60; }
        // }
        if (std::all_of(name.begin(), name.end(),
                        [](unsigned char c){ return std::isdigit(c); })) {
            try { return std::clamp(std::stoi(name), 0, 127); }
            catch (...) { return -1; }                    // was: return 60;
        }

        char pitch = std::toupper(name[0]);
        int pitchClass = 0;
        switch (pitch) {
            case 'C': pitchClass = 0; break; case 'D': pitchClass = 2; break;
            case 'E': pitchClass = 4; break; case 'F': pitchClass = 5; break;
            case 'G': pitchClass = 7; break; case 'A': pitchClass = 9; break;
            // case 'B': pitchClass = 11; break; default: return 60;
            case 'B': pitchClass = 11; break; default: return -1;
        }

        int cursor = 1;
        if (name.length() > 1) {
            if (name[cursor] == '#' || name[cursor] == 's' || name[cursor] == 'S') { pitchClass += 1; cursor++; } 
            else if (name[cursor] == 'b' || name[cursor] == 'B') { pitchClass -= 1; cursor++; }
        }

        int octave = 4; 
        if (cursor < name.length()) {
            try { octave = std::stoi(name.substr(cursor)); } catch (...) {}
        }
        return (octave + 1) * 12 + pitchClass;
    }

    struct SF2Channel {
        int preset = 0;
        float volume = 1.0f;
        float pan = 0.5f;      // 0.0 = left, 0.5 = center, 1.0 = right
        bool drums = false;    // plays the drum bank (128) instead of melodic sounds
        int bank = -1;         // a bank picked from the file's own list; -1 = the default (0, or 128 for drums)
        bool mute = false;
    };
    std::array<SF2Channel, 16> m_channels;


    
    // --- Static GM preset names ---
    static const std::array<std::string, 128> gmPresetNames;

    
public:
    SoundFontEngine() {}
    ~SoundFontEngine() override { shutdown(); }

    bool init(const std::map<std::string, std::string>& params) override {
        

        
        auto get = [&](const std::string& k, const std::string& d) {
            auto it = params.find(k);
            return (it != params.end()) ? it->second : d;
        };
        std::string samples_folder = get("samples_folder", "");
        m_channels[9].drums = true;   // General MIDI: channel 10 is the drum kit
        namespace fs = std::filesystem;
        validNotes.clear();
        std::string sf2_path = "";
        
        // 1. Scan folder to get valid note names
        if (fs::exists(samples_folder) && fs::is_directory(samples_folder)) {
            for (const auto& entry : fs::directory_iterator(samples_folder)) {
                if (entry.is_regular_file()) {
                    if (entry.path().extension() == ".wav") {
                        // Insert the PARSED PITCH, not the raw filename
                        // string — see validNotes' declaration comment for
                        // why (this is what makes "note_C4" and "note_60"
                        // both resolve correctly instead of only ever
                        // matching one exact naming convention).
                        validNotes.insert(parseNoteToMidi(entry.path().stem().string()));
                    } else if (entry.path().extension() == ".sf2" && sf2_path.empty()) {
                        sf2_path = entry.path().string(); // Fallback SF2
                    }
                }
            }
        }
        std::cout << "--- SOUNDFONT ENGINE: Found " << validNotes.size() << " valid UI notes ---\n";

        // 2. Parse JSON Override for SF2 File
        if (params.count("sf2_file")) {
            std::string json_path = params.at("sf2_file");
            if (json_path.find(":\\") != std::string::npos || json_path.find(":/") != std::string::npos || json_path[0] == '/') {
                sf2_path = json_path; 
            } else {
                // relative: from the project root (shared in the repo), else next to the samples
                const std::string fromRoot = INSTALLATION_ROOT + json_path;
                if (fs::exists(fromRoot)) sf2_path = fromRoot;
                else {
                    // A second copy of lepp.dll (loaded as a plugin) has its own globals, so it does not know the
                    // install root: look for it above the samples folder instead.
                    sf2_path = samples_folder + "/" + json_path;
                    std::error_code ec;
                    fs::path up = fs::absolute(samples_folder, ec);
                    for (int i = 0; i < 8 && !ec; ++i, up = up.parent_path()) {
                        if (fs::exists(up / json_path, ec)) { sf2_path = (up / json_path).string(); break; }
                        if (up == up.parent_path()) break;
                    }
                }
            }
        }

        // The file picked on the screen last time wins over the config.
        {
            std::ifstream saved("lepp_soundfont.txt");
            std::string line;
            if (std::getline(saved, line) && !line.empty() && fs::exists(line)) sf2_path = line;
        }
        if (params.count("sample_rate")) { try { m_outputRate = std::stoi(params.at("sample_rate")); } catch (...) {} }

        // 4. Parse Dynamic Parameters
        activePreset = params.count("preset") ? std::stoi(params.at("preset")) : 0;
        masterVolume = params.count("volume") ? std::stof(params.at("volume")) : 1.0f;
        defaultVelocity = params.count("velocity") ? std::stof(params.at("velocity")) : 0.85f;
        maxVoices = params.count("max_voices") ? std::stoi(params.at("max_voices")) : 256;   // an orchestra needs them; only sounding voices cost CPU
        globalTuning = params.count("tuning") ? std::stof(params.at("tuning")) : 0.0f;
        pan = params.count("pan") ? std::stof(params.at("pan")) : 0.5f;
        softVolumeDrop = params.count("soft_volume_drop") ? std::stof(params.at("soft_volume_drop")) : 0.6f;
        smoothedVolumeMult = 1.0f;
        pedalSoft = false;


        // 3. Load the SoundFont. Without one the engine still runs, silently,
        //    until a file is picked on its screen.
        if (sf2_path.empty() || !fs::exists(sf2_path)) {
            std::cout << "[SoundFontEngine] no .sf2 loaded (" << sf2_path << "): silent until one is picked\n";
            m_currentSf2Path.clear();
            return true;
        }
        synth = tsf_load_filename(sf2_path.c_str());
        if (!synth) {
            std::cerr << "[SoundFontEngine] could not read " << sf2_path << ": silent until one is picked" << std::endl;
            m_currentSf2Path.clear();
            return true;
        }
        m_currentSf2Path = sf2_path;
        m_channels[0].preset = activePreset;

        // 5. Apply Settings to TSF
        tsf_set_output(synth, TSF_STEREO_INTERLEAVED, m_outputRate, 0);
        tsf_set_max_voices(synth, maxVoices); // CPU Saver & Auto Voice Stealer!
        tsf_set_volume(synth, masterVolume);

        // 6. Route Channel 0
        tsf_channel_set_presetnumber(synth, 0, activePreset, 0);
        tsf_channel_set_tuning(synth, 0, globalTuning);
        tsf_channel_set_pan(synth, 0, pan);

        std::cout << "--- SOUNDFONT ENGINE: Successfully loaded " << sf2_path << " (Preset " << activePreset << ") ---\n";
        return true;
    }

    // --- STANDARD OVERRIDE (Uses JSON Default Velocity) ---
    // bool noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override {
    //     return noteOn(note_name, timeToNextNote, defaultVelocity);
    // }
   // --- Legacy noteOn (forwards to new overload) ---
    bool noteOn(const std::string& note_name, std::optional<double> timeToNextNote) override {
        return noteOn(note_name, defaultVelocity, 0, timeToNextNote, {});
    }

    // --- NEW: Extended note events with velocity, channel, and extra ---
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> timeToNextNote = std::nullopt,
                const std::any& extra = {}) {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        if (!synth) return false;   // no soundfont picked yet: silent by design

        // Clamp channel
        if (channel < 0 || channel >= 16) channel = 0;
        const bool onPlayChannel = channel == 0;
        if (onPlayChannel) channel = m_playChannel.load(std::memory_order_relaxed);

        // Handle pedals - use the same channel as the note (or global 0 for simplicity)
        if (noteName == "sustain" || noteName == "note_sustain") {
            tsf_channel_midi_control(synth, channel, 64, 127);
            return true;
        }
        if (noteName == "sostenuto" || noteName == "note_sostenuto") {
            tsf_channel_midi_control(synth, channel, 66, 127);
            return true;
        }
        if (noteName == "soft" || noteName == "note_soft") {
            pedalSoft = true;   // global soft pedal – we apply in renderBuffer
            return true;
        }

        // Validate PITCH (not the raw string) — see validNotes' declaration
        // comment: this is deliberately format-agnostic now, so it no
        // longer matters whether the caller used "note_C4" or "note_60".
        int midiNote = parseNoteToMidi(noteName);

        if (midiNote < 0) {
            rtlog::post("[SoundFontEngine] note rejected, not a pitch (pick the Keyboard/MIDI -> SoundFont layer): ", noteName.c_str());
            return false;
        }

        if (!validNotes.empty() && validNotes.find(midiNote) == validNotes.end()) {
            rtlog::post("[SoundFontEngine] note rejected, pitch not in samples_folder: ", noteName.c_str());
            return false;
        }

        // Ensure preset is set on this channel
        int preset = m_channels[channel].preset;
        (void)preset;
        int presetOk = selectPreset(channel);   // GM: channel 10 = drum kit
        if (!presetOk) {
            rtlog::post("[SoundFontEngine] preset missing from the .sf2 for: ", noteName.c_str());
        }

        // Clamp velocity to tsf_channel_note_on's expected 0.0-1.0 range.
        // THE REAL BUG (found and proven via a raw-tsf isolation test): this
        // used to pass `vel * 127` here, but tsf_channel_note_on's `vel`
        // parameter is documented as "velocity as a float between 0.0 ...
        // and 1.0 (full)" -- it does its OWN internal *127 conversion
        // (`midiVelocity = (short)(vel * 127)` inside tsf_note_on). Passing
        // an already-scaled ~114 here meant tsf computed
        // midiVelocity = 114 * 127 = ~14500, wildly outside any real
        // region's 0-127 velocity-layer range -- so EVERY region's
        // `midiVelocity > region->hivel` check failed, no region ever
        // matched, no voice was ever started, and tsf_channel_note_on still
        // returned 1 (success) because "no matching region" isn't itself an
        // error to tsf. This is why every note "succeeded" per the logs but
        // rendered pure digital silence, 100% of the time, for every note,
        // regardless of caller (MidiEditorGame, keyboard hook, everything).
        float vel = std::clamp(velocity, 0.0f, 1.0f);
        // No per-note success logging here on purpose — this fires on every
        // single noteOn during playback, and std::cout/std::endl forces a
        // synchronous flush each time; at real note densities that IS a
        // real, measurable stutter (confirmed against this exact code
        // path). The failure case below stays: it's rare and is genuinely
        // useful for diagnosing "why is this specific note silent."
        if (onPlayChannel) m_noteChannel[midiNote & 127] = channel;
        if (m_channels[channel].mute) return true;
        int voiceOk = tsf_channel_note_on(synth, channel, midiNote, vel);
        if (!voiceOk) {
            rtlog::post("[SoundFontEngine] out of voices for: ", noteName.c_str());
        }
        return true;
    }

    // --- NEW: Extended noteOff with channel ---
    void noteOff(const std::string& noteName, int channel, const std::any& extra = {}) {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        if (!synth) return;

        if (channel < 0 || channel >= 16) channel = 0;

        const bool onPlayChannel = channel == 0;
        if (onPlayChannel) channel = m_playChannel.load(std::memory_order_relaxed);
        // Pedal off - use same channel
        if (noteName == "sustain" || noteName == "note_sustain") {
            tsf_channel_midi_control(synth, channel, 64, 0);
            return;
        }
        if (noteName == "sostenuto" || noteName == "note_sostenuto") {
            tsf_channel_midi_control(synth, channel, 66, 0);
            return;
        }
        if (noteName == "soft" || noteName == "note_soft") {
            pedalSoft = false;
            return;
        }

        int midiNote = parseNoteToMidi(noteName);
        if (midiNote < 0) return;   // silently drop — the noteOn was already rejected
        // Channel 0 means "the channel the panel plays on", which can change while a key
        // is held, so those notes remember where they went. A named channel releases on
        // itself: one memory per pitch stranded a note whenever two channels held that pitch.
        tsf_channel_note_off(synth, onPlayChannel ? m_noteChannel[midiNote & 127] : channel, midiNote);
    }

    // --- Legacy noteOff (forwards to new overload) ---
    void noteOff(const std::string& note_name) override {
        noteOff(note_name, 0, {});
    }

    // void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override {
    //     std::lock_guard<std::recursive_mutex> lock(engineMutex);
    //     if (synth) {
    //         tsf_render_float(synth, outputBuffer, frameCount, 0);
    //     } else {
    //         std::fill(outputBuffer, outputBuffer + (frameCount * 2), 0.0f);
    //     }
    // }

    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override {
        // Never wait on the UI (a soundfont reload holds this for a long time).
        std::unique_lock<std::recursive_mutex> lock(engineMutex, std::try_to_lock);
        if (!lock.owns_lock()) { std::fill(outputBuffer, outputBuffer + (frameCount * 2), 0.0f); return; }
        if (synth) {
            // 1. Let TSF generate the pristine piano audio into the buffer
            tsf_render_float(synth, outputBuffer, frameCount, 0);
            
            // 2. Figure out if we are heading to 100% volume or 60% volume
            float targetMult = pedalSoft ? softVolumeDrop : 1.0f;
            
            // 3. Smoothly apply the volume drop to the buffer (Anti-Click)
            for (size_t i = 0; i < frameCount; ++i) {
                // Glide 0.1% towards target every sample
                smoothedVolumeMult = (0.999f * smoothedVolumeMult) + (0.001f * targetMult);
                
                outputBuffer[i*2]   *= smoothedVolumeMult; // Left channel
                outputBuffer[i*2+1] *= smoothedVolumeMult; // Right channel
            }
        } else {
            std::fill(outputBuffer, outputBuffer + (frameCount * 2), 0.0f);
        }
    }

    // Per-channel rendering (per-channel effects): every MIDI channel into
    // its own buffer, with the same soft-pedal volume glide as renderBuffer().
    bool canRenderChannels() const override { return true; }
    bool renderChannels(float* const* outs, int n, size_t frameCount, long long) override {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        if (!synth || n <= 0) { for (int c = 0; c < n; ++c) std::fill(outs[c], outs[c] + frameCount * 2, 0.0f); return true; }
        tsf_render_float_channels(synth, outs, n, (int)frameCount);
        const float targetMult = pedalSoft ? softVolumeDrop : 1.0f;
        for (size_t i = 0; i < frameCount; ++i) {
            smoothedVolumeMult = (0.999f * smoothedVolumeMult) + (0.001f * targetMult);
            for (int c = 0; c < n; ++c) { outs[c][i * 2] *= smoothedVolumeMult; outs[c][i * 2 + 1] *= smoothedVolumeMult; }
        }
        return true;
    }

    void shutdown() override {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        // if (synth) {
        //     tsf_close(synth);
        //     synth = nullptr;
        // }
        if (synth) {
            tsf_channel_midi_control(synth, 0, 64, 0); // Release pedals on shutdown
            tsf_channel_midi_control(synth, 0, 66, 0);
            pedalSoft = false;
            
            tsf_close(synth);
            synth = nullptr;
        }
    }


    std::string statusNote() const override { return synth ? "" : "No soundfont loaded: silent"; }

    // --- UI overrides ---
    void drawCustomUI() override { renderUI(); }
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;

    void drawCustomChannelUI() override { renderChannelUI(); }
    void renderUI();
    void renderChannelUI();


    // --- IChannel overrides ---
    int getChannelCount() const override { return 16; }
    std::string getChannelName(int channel) const override;
    void setChannelPreset(int channel, int preset) override;
    // The channel's sound: its own bank when one was picked, else the default one.
    int selectPreset(int ch) {
        const SF2Channel& c = m_channels[ch];
        return c.bank >= 0 ? tsf_channel_set_bank_preset(synth, ch, c.bank, c.preset)
                           : tsf_channel_set_presetnumber(synth, ch, c.preset, c.drums);
    }
    int  getChannelPreset(int channel) const override;
    void setChannelVolume(int channel, float vol) override;
    float getChannelVolume(int channel) const override;
    void setChannelMute(int channel, bool mute) override;
    bool getChannelMute(int channel) const override;

};




// ============================================================================
// GM Preset Names
// ============================================================================
inline const std::array<std::string, 128> SoundFontEngine::gmPresetNames = {{
    "Acoustic Grand", "Bright Acoustic", "Electric Grand", "Honky-tonk",
    "Electric Piano 1", "Electric Piano 2", "Harpsichord", "Clavinet",
    "Celesta", "Glockenspiel", "Music Box", "Vibraphone",
    "Marimba", "Xylophone", "Tubular Bells", "Dulcimer",
    "Drawbar Organ", "Percussive Organ", "Rock Organ", "Church Organ",
    "Reed Organ", "Accordion", "Harmonica", "Tango Accordion",
    "Nylon String Guitar", "Steel String Guitar", "Jazz Guitar",
    "Clean Guitar", "Muted Guitar", "Overdriven Guitar", "Distortion Guitar",
    "Guitar Harmonics",
    "Acoustic Bass", "Electric Bass (Finger)", "Electric Bass (Pick)",
    "Fretless Bass", "Slap Bass 1", "Slap Bass 2", "Synth Bass 1", "Synth Bass 2",
    "Violin", "Viola", "Cello", "Contrabass",
    "Tremolo Strings", "Pizzicato Strings", "Orchestral Harp", "Timpani",
    "String Ensemble 1", "String Ensemble 2", "Synth Strings 1", "Synth Strings 2",
    "Choir Aahs", "Voice Oohs", "Synth Voice", "Orchestra Hit",
    "Trumpet", "Trombone", "Tuba", "Muted Trumpet",
    "French Horn", "Brass Section", "Synth Brass 1", "Synth Brass 2",
    "Soprano Sax", "Alto Sax", "Tenor Sax", "Baritone Sax",
    "Oboe", "English Horn", "Bassoon", "Clarinet",
    "Piccolo", "Flute", "Recorder", "Pan Flute",
    "Blown Bottle", "Shakuhachi", "Whistle", "Ocarina",
    "Square Lead", "Saw Lead", "Calliope Lead", "Chiff Lead",
    "Charang Lead", "Voice Lead", "Fifths Lead", "Bass + Lead",
    "New Age Pad", "Warm Pad", "Polysynth Pad", "Choir Pad",
    "Bowed Pad", "Metallic Pad", "Halo Pad", "Sweep Pad",
    "Rain Effect", "Soundtrack", "Crystal", "Atmosphere",
    "Brightness", "Goblin", "Echoes", "Sci-Fi",
    "Sitar", "Banjo", "Shamisen", "Koto",
    "Kalimba", "Bagpipe", "Fiddle", "Shanai",
    "Tinkle Bell", "Agogo", "Steel Drums", "Woodblock",
    "Taiko Drum", "Melodic Tom", "Synth Drum", "Reverse Cymbal",
    "Guitar Fret Noise", "Breath Noise", "Seashore", "Bird Tweet",
    "Telephone", "Helicopter", "Applause", "Gunshot"
}};

// ============================================================================
// IChannel implementation
// ============================================================================
inline std::string SoundFontEngine::getChannelName(int channel) const {
    if (channel < 0 || channel >= 16) return "Invalid";
    return "MIDI Ch " + std::to_string(channel + 1);
}

inline void SoundFontEngine::setChannelPreset(int channel, int preset) {
    if (channel < 0 || channel >= 16) return;
    m_channels[channel].preset = std::clamp(preset, 0, 127);
    if (synth) {
        selectPreset(channel);
    }
}

inline int SoundFontEngine::getChannelPreset(int channel) const {
    if (channel < 0 || channel >= 16) return 0;
    return m_channels[channel].preset;
}

inline void SoundFontEngine::setChannelVolume(int channel, float vol) {
    if (channel < 0 || channel >= 16) return;
    m_channels[channel].volume = std::clamp(vol, 0.0f, 1.0f);
    if (synth) tsf_channel_set_volume(synth, channel, m_channels[channel].mute ? 0.0f : m_channels[channel].volume);
}

inline float SoundFontEngine::getChannelVolume(int channel) const {
    if (channel < 0 || channel >= 16) return 1.0f;
    return m_channels[channel].volume;
}

inline void SoundFontEngine::setChannelMute(int channel, bool mute) {
    if (channel < 0 || channel >= 16) return;
    m_channels[channel].mute = mute;
    if (synth) tsf_channel_set_volume(synth, channel, mute ? 0.0f : m_channels[channel].volume);
}

inline bool SoundFontEngine::getChannelMute(int channel) const {
    if (channel < 0 || channel >= 16) return false;
    return m_channels[channel].mute;
}

// ============================================================================
// UI rendering
// ============================================================================
inline void SoundFontEngine::renderUI() {
    std::lock_guard<std::recursive_mutex> lock(engineMutex);

    // ─── Master Section (unchanged) ──────────────────────────────────────────
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("MASTER");
    ImGui::PopStyleColor();
    ImGui::Separator();
    if (ImGui::SliderFloat("Volume", &masterVolume, 0.0f, 2.0f, "%.2f")) {
        if (synth) tsf_set_volume(synth, masterVolume);
    }
    if (ImGui::SliderFloat("Default Velocity", &defaultVelocity, 0.0f, 1.0f, "%.2f")) {}
    if (ImGui::SliderInt("Max Voices", &maxVoices, 16, 256)) {
        if (synth) tsf_set_max_voices(synth, maxVoices);
    }
    if (ImGui::SliderFloat("Tuning (semitones)", &globalTuning, -12.0f, 12.0f, "%.1f")) {
        if (synth) tsf_channel_set_tuning(synth, 0, globalTuning);
    }
    if (ImGui::SliderFloat("Pan", &pan, 0.0f, 1.0f, "%.2f")) {
        if (synth) tsf_channel_set_pan(synth, 0, pan);
    }
    ImGui::Spacing();

    // ─── Pedals ──────────────────────────────────────────────────────────────
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("PEDALS");
    ImGui::PopStyleColor();
    ImGui::Separator();
    bool soft = pedalSoft;
    if (ImGui::Checkbox("Soft Pedal", &soft)) {
        pedalSoft = soft;
    }
    ImGui::Spacing();

    // ─── SoundFont File ──────────────────────────────────────────────────────
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("SOUNDFONT");
    ImGui::PopStyleColor();
    ImGui::Separator();

    // Display path (shortened)
    std::string displayPath = m_currentSf2Path;
    if (displayPath.size() > 60) {
        displayPath = "..." + displayPath.substr(displayPath.size() - 57);
    }
    ImGui::Text("Current: %s", displayPath.c_str());

    if (ImGui::Button("Browse...", ImVec2(100, 0))) {
        char szFile[260] = { 0 };
        OPENFILENAMEA ofn;
        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = NULL;
        ofn.lpstrFile = szFile;
        ofn.nMaxFile = sizeof(szFile);
        ofn.lpstrFilter = "SoundFont Files (*.sf2)\0*.sf2\0All Files\0*.*\0";
        ofn.nFilterIndex = 1;
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameA(&ofn)) {
            std::string newPath = szFile;
            if (std::filesystem::exists(newPath)) {
                reloadSoundFont(newPath);
            }
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload", ImVec2(80, 0))) {
        if (!m_currentSf2Path.empty() && std::filesystem::exists(m_currentSf2Path)) {
            reloadSoundFont(m_currentSf2Path);
        }
    }
    ImGui::Spacing();

    // ─── Channel List + Detail Panel ──────────────────────────────────────
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("CHANNELS");
    ImGui::PopStyleColor();
    ImGui::Separator();

    // Two columns: left (list) 30%, right (details) 70%
    ImGui::BeginChild("ChannelsLeft", ImVec2(ImGui::GetContentRegionAvail().x * 0.3f, 0), true);
    for (int ch = 0; ch < 16; ++ch) {
        // Build a label: "Ch X: PresetName"
        int preset = m_channels[ch].preset;
        std::string presetName = (preset >= 0 && preset < 128) ? gmPresetNames[preset] : "Unknown";
        std::string label = "Ch " + std::to_string(ch + 1) + ": " + presetName.substr(0, 12);
        bool isSelected = (m_selectedChannel == ch);
        if (ImGui::Selectable(label.c_str(), isSelected)) {
            m_selectedChannel = ch;
        }
        // Show a tiny volume bar and mute status
        float vol = m_channels[ch].volume;
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 60);
        ImGui::Text("%s", m_channels[ch].mute ? "M" : " ");
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - 30);
        ImGui::ProgressBar(vol, ImVec2(25, 10), "");
    }
    ImGui::EndChild();

    ImGui::SameLine();

    // Right panel: details for selected channel
    ImGui::BeginChild("ChannelsRight", ImVec2(0, 0), true);
    int ch = m_selectedChannel;
    if (ch >= 0 && ch < 16) {
        ImGui::Text("Channel %d", ch + 1);
        ImGui::Separator();

        // ── Preset (circular knob style – we use a slider with a custom label) ──
        ImGui::Text("Preset");
        int currentPreset = m_channels[ch].preset;
        // Use a slider with a wide label and small width; we'll dress it up.
        ImGui::PushID(ch);
        if (ImGui::SliderInt("##preset", &currentPreset, 0, 127, "")) {
            m_channels[ch].preset = currentPreset;
            applyChannelSettings(ch);
        }
        ImGui::PopID();
        // Display the full preset name below the knob
        std::string fullName = (currentPreset >= 0 && currentPreset < 128) ? gmPresetNames[currentPreset] : "Unknown";
        ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1.0f), "%s", fullName.c_str());

        // ── Volume ──
        float vol = m_channels[ch].volume;
        if (ImGui::SliderFloat("Volume", &vol, 0.0f, 1.0f, "%.2f")) {
            m_channels[ch].volume = vol;
            applyChannelSettings(ch);
        }

        // ── Pan ──
        float panVal = m_channels[ch].pan;
        if (ImGui::SliderFloat("Pan", &panVal, 0.0f, 1.0f, "%.2f")) {
            m_channels[ch].pan = panVal;
            applyChannelSettings(ch);
        }

        // ── Mute ──
        bool mute = m_channels[ch].mute;
        if (ImGui::Checkbox("Mute", &mute)) {
            m_channels[ch].mute = mute;
            // No TSF call needed – we handle mute in noteOn/Off by checking this flag.
        }
    }
    ImGui::EndChild();
}



inline bool SoundFontEngine::reloadSoundFont(const std::string& newPath) {
    if (!std::filesystem::exists(newPath)) return false;
    // Read it BEFORE taking the lock: notes reach this engine on the audio thread,
    // which must not sit behind a file load.
    tsf* fresh = tsf_load_filename(newPath.c_str());
    if (!fresh) {
        std::cerr << "[SoundFontEngine] Failed to reload: " << newPath << std::endl;
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(engineMutex);
    if (synth) tsf_close(synth);
    synth = fresh;
    { std::ofstream saved("lepp_soundfont.txt", std::ios::trunc); saved << newPath << "\n"; }
    tsf_set_output(synth, TSF_STEREO_INTERLEAVED, m_outputRate, 0);
    tsf_set_max_voices(synth, maxVoices);
    tsf_set_volume(synth, masterVolume);
    for (int ch = 0; ch < 16; ++ch) {
        applyChannelSettings(ch);
    }
    tsf_channel_set_tuning(synth, 0, globalTuning);
    m_currentSf2Path = newPath;
    return true;
}



inline void SoundFontEngine::applyChannelSettings(int channel) {
    if (!synth || channel < 0 || channel >= 16) return;
    selectPreset(channel);
    tsf_channel_set_volume(synth, channel, m_channels[channel].volume);
    tsf_channel_set_pan(synth, channel, m_channels[channel].pan);
    // Mute is not a TSF parameter; we handle it in noteOn/Off by skipping muted channels.
}


inline void SoundFontEngine::renderChannelUI() {
    if (ImGui::BeginTable("ChannelTable", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Ch", ImGuiTableColumnFlags_WidthFixed, 40);
        ImGui::TableSetupColumn("Preset", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Volume", ImGuiTableColumnFlags_WidthFixed, 100);
        ImGui::TableSetupColumn("Mute", ImGuiTableColumnFlags_WidthFixed, 60);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        for (int ch = 0; ch < 16; ++ch) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("%d", ch + 1);

            ImGui::TableSetColumnIndex(1);
            int currentPreset = m_channels[ch].preset;
            if (ImGui::Combo(("##preset" + std::to_string(ch)).c_str(), &currentPreset,
                             [](void* data, int idx, const char** out_text) {
                                 auto* names = (const std::array<std::string, 128>*)data;
                                 *out_text = (*names)[idx].c_str();
                                 return true;
                             }, (void*)&gmPresetNames, 128, 20)) {
                setChannelPreset(ch, currentPreset);
            }

            ImGui::TableSetColumnIndex(2);
            float vol = m_channels[ch].volume;
            if (ImGui::SliderFloat(("##vol" + std::to_string(ch)).c_str(), &vol, 0.0f, 1.0f, "%.2f")) {
                setChannelVolume(ch, vol);
            }

            ImGui::TableSetColumnIndex(3);
            bool mute = m_channels[ch].mute;
            if (ImGui::Checkbox(("##mute" + std::to_string(ch)).c_str(), &mute)) {
                setChannelMute(ch, mute);
            }

            ImGui::TableSetColumnIndex(4);
            ImGui::Text("%s", gmPresetNames[currentPreset].c_str());
        }
        ImGui::EndTable();
    }
}

// ─── Raylib screen: lepp_fxui.exe "panel" ────────────────────────────────────
inline bool SoundFontEngine::createRaylibScreen() {
    using namespace fxpanel;
    auto locked = [this](auto fn) { std::lock_guard<std::recursive_mutex> lock(engineMutex); fn(); };
    std::vector<Row> rows = {
        knob("VOLUME", "MASTER", 0.f, 2.f, [this] { return masterVolume; }, [this, locked](float v) { locked([&] { masterVolume = v; if (synth) tsf_set_volume(synth, v); }); }),
        knob("VELOCITY", "MASTER", defaultVelocity, 0.f, 1.f),
        knob("VOICES", "MASTER", 16.f, 256.f, [this] { return (float)maxVoices; }, [this, locked](float v) { locked([&] { maxVoices = (int)v; if (synth) tsf_set_max_voices(synth, maxVoices); }); }),
        knob("TUNING", "MASTER", -12.f, 12.f, [this] { return globalTuning; }, [this, locked](float v) { locked([&] { globalTuning = v; if (synth) tsf_channel_set_tuning(synth, 0, v); }); }),
        knob("PAN", "MASTER", 0.f, 1.f, [this] { return pan; }, [this, locked](float v) { locked([&] { pan = v; if (synth) tsf_channel_set_pan(synth, 0, v); }); }),
        toggle("SOFT", "MASTER", [this] { return pedalSoft ? 1.f : 0.f; }, [this](float v) { pedalSoft = v > 0.5f; }),
        button("LOAD .SF2", "SOUNDFONT", [this] {
            char file[260] = { 0 };
            OPENFILENAMEA ofn; ZeroMemory(&ofn, sizeof(ofn));
            ofn.lStructSize = sizeof(ofn); ofn.lpstrFile = file; ofn.nMaxFile = sizeof(file);
            ofn.lpstrFilter = "SoundFont Files (*.sf2)\0*.sf2\0All Files\0*.*\0"; ofn.nFilterIndex = 1;
            ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
            if (GetOpenFileNameA(&ofn) && std::filesystem::exists(file)) reloadSoundFont(file);
        }),
        button("RELOAD", "SOUNDFONT", [this] { if (std::filesystem::exists(m_currentSf2Path)) reloadSoundFont(m_currentSf2Path); }),
    };
    auto names = std::make_shared<std::string>();   // which file the name table was filled from
    return open(m_ui, this, "sf", "LEPP SoundFont", std::move(rows), [this, names](fxui::Shared& s) {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        for (int ch = 0; ch < 16; ++ch) {
            s.chPreset[ch] = m_channels[ch].preset; s.chVol[ch] = m_channels[ch].volume; s.chMute[ch] = m_channels[ch].mute;
        }
        s.playChannel = m_playChannel.load();
        for (int ch = 0; ch < 16; ++ch) { s.chDrums[ch] = m_channels[ch].drums; s.chPan[ch] = m_channels[ch].pan; }
        for (int ch = 0; ch < 16; ++ch) s.chBank[ch] = m_channels[ch].bank;
        if (s.presetName[0][0] == 0 || *names != m_currentSf2Path) {   // only when the file changes
            *names = m_currentSf2Path;
            // the file's own list: every preset in it, whatever bank
            struct E { int bank, prog; std::string name; };
            std::vector<E> list;
            const int n = synth ? tsf_get_presetcount(synth) : 0;
            for (int i = 0; i < n; ++i) {
                int b = 0, pr = 0;
                if (!tsf_preset_bank_program(synth, i, &b, &pr)) continue;
                const char* nm = tsf_get_presetname(synth, i);
                list.push_back({ b, pr, nm && *nm ? std::string(nm) : "Preset " + std::to_string(pr) });
            }
            std::sort(list.begin(), list.end(), [](const E& a, const E& b) { return a.bank != b.bank ? a.bank < b.bank : a.prog < b.prog; });
            s.sfCount = (int32_t)std::min<size_t>(list.size(), 512);
            for (int i = 0; i < s.sfCount; ++i) {
                s.sfBank[i] = (int16_t)list[(size_t)i].bank; s.sfProg[i] = (int16_t)list[(size_t)i].prog;
                copyText(s.sfName[i], sizeof(s.sfName[i]), list[(size_t)i].name);
            }
            for (int p = 0; p < 128; ++p) {
                const int idx = synth ? tsf_get_presetindex(synth, 0, p) : -1;
                s.presetExists[p] = idx >= 0;
                const char* own = idx >= 0 ? tsf_get_presetname(synth, idx) : nullptr;
                copyText(s.presetName[p], sizeof(s.presetName[p]), own && *own ? std::string(own) : std::string(gmPresetNames[p]));
                const int kit = synth ? tsf_get_presetindex(synth, 128, p) : -1;
                s.kitExists[p] = kit >= 0;
                const char* kitOwn = kit >= 0 ? tsf_get_presetname(synth, kit) : nullptr;
                copyText(s.kitName[p], sizeof(s.kitName[p]), kitOwn && *kitOwn ? std::string(kitOwn) : "Kit " + std::to_string(p));
            }
        }
        s.textCount = 1;
        copyText(s.tapePath, sizeof(s.tapePath), m_currentSf2Path);   // the cassette's label
        copyText(s.text[0], sizeof(s.text[0]), m_currentSf2Path.empty() ? std::string("No soundfont loaded: silent. Click LOAD .SF2 to pick one.")
                 : std::filesystem::path(m_currentSf2Path).filename().string());
    }, [this](const fxui::Cmd& c) {
        std::lock_guard<std::recursive_mutex> lock(engineMutex);
        if (c.kind == fxui::SfPreset) setChannelPreset(c.a, c.b);
        else if (c.kind == fxui::SfPick && c.a >= 0 && c.a < 16) {   // from the file's own list
            m_channels[c.a].bank = c.b / 128;
            m_channels[c.a].drums = c.b / 128 == 128;
            setChannelPreset(c.a, c.b % 128);
        }
        else if (c.kind == fxui::SfVolume) setChannelVolume(c.a, c.f);
        else if (c.kind == fxui::SfMute) setChannelMute(c.a, c.b != 0);
        else if (c.kind == fxui::SfPlayChannel) m_playChannel.store(std::clamp(c.a, 0, 15));
        else if (c.kind == fxui::SfPan && c.a >= 0 && c.a < 16) {
            m_channels[c.a].pan = std::clamp(c.f, 0.f, 1.f);
            if (synth) tsf_channel_set_pan(synth, c.a, m_channels[c.a].pan);
        } else if (c.kind == fxui::SfDrums && c.a >= 0 && c.a < 16) {
            m_channels[c.a].drums = c.b != 0;
            m_channels[c.a].bank = -1;   // the DR switch goes back to the default banks
            setChannelPreset(c.a, m_channels[c.a].preset);
        }
    });
}
