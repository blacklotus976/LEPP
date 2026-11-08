// Script.h -- events: what the mouth does when the pedal fires.
//
// A .hot file is a list of events. Example:
//
//   event footi
//     duration 1800          # ms for the whole event
//     say fooooooti          # letters; a run of N letters = N time units
//                            # -> F:1 UW:6 T:1 IY:1  (9 parts, 1/9 + 6/9 + 1/9 + 1/9)
//
//   event van
//     duration 2600
//     phonemes V:1 AE:2 N:1 HH:1 AA:8 L:1 EH:1 N:2   # explicit ARPAbet with weights
//
//   event lolo               # free play: no text, just articulators
//     duration 2000
//     pose jaw=0.5 tip_out=1 lip_lower=-0.4           # held for the event
//     key 0    tip_lat=-1                              # keyframes (ms)
//     key 1000 tip_lat=1
//     lfo tip_lat sine 6 1.0                           # articulator shape Hz depth [offset]
//     voice on                                        # guitar sounds through (default on)
//
// Options per event: clock playing|free (advance only while you play, or
// always), loop on|off, end dry|hold (after the event: back to the clean
// guitar, or keep the last mouth shape).
#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include "hotstuff/Geometry.h"

namespace hotstuff {

struct Segment { int phoneme; float t0, t1; };   // ms
struct Keyframe { float t; uint32_t mask; Pose pose; };
enum class LfoShape { Sine, Triangle, Square, Saw };
struct Lfo { int art; LfoShape shape; float hz, depth, offset; };
// One frame of movement copied from a real voice (tools/speech_copy.py).
struct TrackFrame { float levelDb; Pose pose; };
// One frame of a voice as a tube (tools/make_phrase.py, Wakita 1973): the shape of the
// tube at this moment, how strong, and whether the folds were vibrating.
constexpr int kShapeSections = 21;   // WordTube::kSections
struct ShapeFrame { float gain, voiced; float area[kShapeSections]; };

struct Event {
    std::string name;
    std::string sourceText;          // the say/phonemes line, for display
    float durationMs = 1500;
    bool  clockWhilePlaying = false; // false: a continuous filter over the whole wave (spam notes freely); "clock playing" = follow playing
    bool  loop = false;
    bool  endHold = false;
    bool  voice = true;              // free play: guitar passes as voicing
    std::vector<Segment> segments;
    bool  hasBasePose = false;
    uint32_t baseMask = 0;
    Pose  basePose{};
    std::vector<Keyframe> keys;
    std::vector<Lfo> lfos;
    std::vector<TrackFrame> track;   // "track file": mouth shape and level every trackStepMs, under the consonant gestures
    std::vector<ShapeFrame> shapes;  // "shapes file": the words, as the tube's shape over time
    float shapeStepMs = 5.f;
    float trackStepMs = 5.f;
    bool  trackLevelOnly = false;    // "track file level": the phoneme gestures move the mouth, the track only sets the level
};

struct EventLibrary {
    std::vector<Event> events;
    std::vector<std::string> errors;
    int find(const std::string& name) const;
};

// Text -> weighted phonemes ("fooooooti" -> F:1 UW:6 T:1 IY:1).
struct WeightedPhoneme { int phoneme; float weight; };
std::vector<WeightedPhoneme> spellToPhonemes(const std::string& text, std::string* err = nullptr);
std::vector<WeightedPhoneme> parsePhonemeList(const std::string& text, std::string* err = nullptr);
std::string describe(const std::vector<WeightedPhoneme>& w);

// Lay weighted phonemes over a duration.
void layout(Event& e, const std::vector<WeightedPhoneme>& w);

EventLibrary parseLibrary(const std::string& text);
EventLibrary loadLibrary(const std::string& path);
std::string serializeLibrary(const EventLibrary& lib);

// Convenience: one event from a say-string.
Event makeSayEvent(const std::string& name, const std::string& text, float durationMs);

} // namespace hotstuff
