// GuitarStringEngine.h
// An IMusicEngine that plays the headless Floyd guitar: a physical model of a
// real electric guitar (HeadlessFloydModel.h) with a floating Floyd Rose bar,
// a trigger lever per string, H / S / Sus / H pickups on a 4-way lever, a
// sustainer, a half-fretted neck (low E A D fretless, G B E fretted) and a
// 12-key mini piano. Its screen (lepp_fxui.exe "guitar") draws the guitar in
// 3D and plays it with the mouse.
//
// Three ways in, all thread-safe (they queue; the audio thread applies them):
//   - guitar::PlayEvent in noteOn/noteOff's `extra` (the fretboard input, the
//     screen, anything else): pluck by pitch, press / lift / tap / slide,
//     bends, bar, triggers, piano, pickup lever;
//   - plain note names (MIDI, keyboard): each note takes the string it fits
//     best, as a player would;
//   - the public methods below, for code that holds the engine.
// Strings count from the lowest: 0 = low E. Neck positions are mm from the nut.
#pragma once
#include "IMusicEngine.h"
#include "GuitarProtocol.h"
#include "FxPanel.h"
#include "HeadlessFloydModel.h"
#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

// One string's current state for a visualizer: where is it RIGHT NOW.
struct GuitarStringGraphicsState {
    double freqHz = 0.0;
    bool engaged = false; // a finger is holding it down
    bool active = false;  // still audibly ringing
    double openHz = 0.0;  // the open string this pitch is fretted from
    float level = 0.0f;   // current amplitude
};

// A finger on the neck, as listed by closedFrets().
struct GuitarFingerDown {
    int string = 0, finger = 0;
    float mm = 0.f;       // mm from the nut
    float fret = 0.f;     // the same place as a (fractional) fret number
    int stoppingFret = 0; // fretted strings: the fret wire that sets the note (0 = fretless)
    int contact = 0;      // hfloyd::Contact of the string (for the finger nearest the bridge)
    bool sounding = false;// this finger is the one nearest the bridge, so it sets the pitch
};

class GuitarStringEngine;

class GuitarStringPanel : public ImGuiPanel {
public:
    GuitarStringPanel(GuitarStringEngine* eng) : m_engine(eng) {}
protected:
    void onFrame(ImGuiIO&, int W, int H) override;
private:
    GuitarStringEngine* m_engine;
};

class GuitarStringEngine : public IMusicEngine {
public:
    bool init(const std::map<std::string, std::string>& params) override;

    // Plain note path: each note takes the string it fits best.
    bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote) override;
    void noteOff(const std::string& noteName) override;
    // Rich path: a guitar::PlayEvent carried in `extra`.
    bool noteOn(const std::string& noteName, std::optional<double> timeToNextNote, const std::any& extra);
    void noteOff(const std::string& noteName, const std::any& extra);

    void renderBuffer(float* outputBuffer, size_t frameCount, long long globalSampleCounter) override;

    // --- IChannel overrides ---
    int getChannelCount() const override { return 1; }
    std::string getChannelName(int) const override { return "Guitar"; }
    void setChannelPreset(int, int) override {}
    int  getChannelPreset(int) const override { return 0; }
    void setChannelVolume(int, float) override {}
    float getChannelVolume(int) const override { return 1.0f; }
    void setChannelMute(int, bool) override {}
    bool getChannelMute(int) const override { return false; }

    // --- Extended note events (forward to the rich path so a guitar::PlayEvent
    //     in `extra` survives -- Runtime/bridge always call THESE overloads) ---
    bool noteOn(const std::string& noteName, float velocity, int channel,
                std::optional<double> timeToNextNote = std::nullopt,
                const std::any& extra = {}) override {
        return noteOn(noteName, timeToNextNote, extra);
    }
    void noteOff(const std::string& noteName, int channel, const std::any& extra = {}) override {
        noteOff(noteName, extra);
    }

    void shutdown() override;

    // ── Playing it from code ──────────────────────────────────────────────
    // Right hand. pickMm: from the bridge (<= 0: the default spot).
    void pluck(int string, float velocity = 0.8f, float pickMm = 0.f);
    void pinchPluck(int string, float velocity = 0.8f, float pickMm = 0.f, int harmonic = 0);
    void mute(int string, float amount);                 // palm: 0..1, string -1 = all
    // Left hand. A finger presses at mm from the nut; the same finger again slides.
    void press(int string, int finger, float mmFromNut);
    void pressFret(int string, int finger, float fret);  // by fret number (default way); fractional OK
    void lift(int string, int finger, float pullOffSnap = 0.f);
    void liftAll(int string);
    void tap(int string, int finger, float mmFromNut, float velocity = 0.8f);
    void bendMm(int string, float mm);
    void bendSemitones(int string, float semitones);
    // Every finger down right now, string by string.
    std::vector<GuitarFingerDown> closedFrets() const;
    // Tremolo: bar -1 pull .. +1 push; held = false lets it spring back.
    void setBar(float push, bool held = true, float seconds = 0.f);
    void barWobble(float depth, float rateHz);            // shake the bar, 0 stops
    void setTrigger(int string, float pull, float seconds = 0.f);   // -1 push (sink) .. +1 pull (tight)
    // Timed hand moves: bend in semitones, finger vibrato, a slide to a place.
    void bendTo(int string, float semitones, float seconds);
    void vibrato(int string, float depthSemitones, float rateHz);
    void slideTo(int string, int finger, float mmFromNut, float seconds);
    // A whole note, played the way the spec says (guitar::NoteSpec in GuitarProtocol.h),
    // and its end. name is the pitch ("E4"); the spec may be empty.
    void playNote(const std::string& name, const guitar::NoteSpec& spec);
    void endNote(const std::string& name);
    void setTriggerRange(int string, float saddleMm);    // knob: 0.3 .. 1.5 mm at full lever
    void setTriggerStrength(int string, float newtons);  // knob: 0.6 .. 4 N at the finger
    // Electrics.
    void setPickup(int position);                        // 0 bridge H, 1 single, 2 Sus, 3 neck H
    void setSustain(bool on);
    void pianoKey(int key, bool down, float velocity = 0.8f);

    // The whole guitar as the audio thread last saw it.
    hfloyd::View view() const;
    std::vector<GuitarStringGraphicsState> graphicsStringStates() const;

protected:
    bool createScreen() override;
    void destroyScreen() override;
    bool hasRaylibScreen() const override { return true; }
    bool createRaylibScreen() override;
    void destroyRaylibScreen() override { m_ui.close(); }
    FxUiHost m_ui;
    void drawCustomChannelUI() override;
    friend class GuitarStringPanel;

private:
    // Everything that changes the model goes through here, to the audio thread.
    struct Cmd {
        enum Op { Pluck, Pinch, Mute, Release, Press, PressFret, Lift, LiftAll, Tap, TapFret, Bend, BendSemis,
                  Bar, Trigger, TrigRange, TrigStrength, Pickup, PianoKey, OpenHz, BendTo, Vibrato, SlideTo, Wobble } op;
        int s = 0, i = 0; float a = 0, b = 0; bool flag = false;
        float delay = 0;   // seconds to wait before it happens
    };
    void push(const Cmd& c);
    void apply(const Cmd& c);
    void playEvent(const guitar::PlayEvent& ev);

    hfloyd::Model m_model;               // audio thread only (and init)
    std::mutex m_cmdMutex;
    std::vector<Cmd> m_pending, m_work, m_later;
    mutable std::mutex m_viewMutex;
    hfloyd::View m_view{};
    std::vector<float> m_mono;
    int m_sampleRate = 48000;

    // Knobs: the screen and the panel write, the audio thread copies them in.
    struct KnobSet {
        std::atomic<float> gain[4], amp[4];
        std::atomic<float> volume{ 0.8f }, tone{ 0.75f }, susDrive{ 0.6f }, susHarm{ 0.f };
        std::atomic<float> pianoGain{ 0.3f }, pianoAmp{ 0.7f }, pianoOct{ 0.f }, pickMm{ 85.f };
        std::atomic<bool>  sustain{ false }, cab{ true };
        std::atomic<int>   pickup{ 0 };
        std::atomic<float> range[6], strength[6];
    } m_knobs;

    std::unique_ptr<GuitarStringPanel> m_panel;
    struct NoteRec { int string = -1; guitar::NoteSpec spec; };
    std::mutex m_noteMutex;
    std::map<std::string, NoteRec> m_notes;   // sounding notes by name, for their noteOff
    int m_screenHeld[hfloyd::kMaxStrings] = {};   // screen: fingers the mouse holds, as a bit mask
};
