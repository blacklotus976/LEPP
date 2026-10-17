// Phonemes.h -- the generic "how a human moves to make this sound" map.
//
// Each phoneme is a GESTURE in articulatory space (Browman & Goldstein 1992,
// "Articulatory phonology"): a target pose for the articulators it controls,
// plus its constriction (place + degree, the "tract variables" of Saltzman &
// Munhall 1989) and its source behaviour (voicing, frication, burst,
// aspiration). Articulators a consonant does not control keep moving toward
// the neighbouring vowel -- that is coarticulation, for free.
//
// The body (Body in Geometry.h) is separate: the same gesture lands on any
// mouth. The vowel poses were placed by a physics search (tools/calibrate)
// so that the 14.5 cm female body hits the Hillenbrand et al. (1995) female
// formant means; nothing was learned from audio.
#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include "hotstuff/Geometry.h"

namespace hotstuff {

enum class PKind : uint8_t { Vowel, Stop, Fricative, Nasal, Approximant, Aspirate, Silence, Trill };

struct PhonemeDef {
    const char* sym;            // ARPAbet-ish symbol used in scripts ("F", "UW", "T", "IY", ...)
    PKind kind;
    Pose  pose;                 // target
    uint32_t mask;              // bit a set = this gesture controls articulator a
    bool  voiced;
    const char* place;          // Geometry::landmarkCm name, or nullptr
    float constrictArea;        // cm^2 at the place (0 = full closure), <0 = none
    float fric;                 // frication strength at the constriction
    float burst;                // release burst strength (stops)
    float aspirationMs;         // voice onset time after release (voiceless stops) / h
};

const std::vector<PhonemeDef>& phonemeTable();
const PhonemeDef* findPhoneme(const std::string& sym);
int phonemeIndex(const std::string& sym);

// Mode A (sound enters at the back of the mouth, like a talk-box tube):
// the same vowel needs a different mouth shape -- exactly what a talk-box
// player learns. Returns the Mode-A pose for a vowel, or nullptr (use pose).
const Pose* modeAPose(int phonemeIndex);
// Pose to use for a phoneme in a given mode.
const Pose& poseFor(int phonemeIndex, bool modeA);

// Mutable copy for calibration tools.
std::vector<PhonemeDef>& phonemeTableMutable();

} // namespace hotstuff
