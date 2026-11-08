// AudioFile.h -- finished audio to MP3, and a clean rate change for export.
#pragma once
#include <string>
#include <vector>

namespace lepp_rec {
bool writeMp3File(const std::string& path, const std::vector<float>& stereo, int rate, std::string& err);   // the encoder built into Windows (44.1 or 48 kHz)
// The same limiter the speakers get: untouched under the ceiling, over it the gain ducks
// at once and recovers over 80 ms. Files then sound as heard, never squared off. Returns the lowest gain.
float limitLikeSpeakers(std::vector<float>& stereo, int rate);
std::vector<float> resampleStereo(const std::vector<float>& in, int fromRate, int toRate);                   // windowed sinc
} // namespace lepp_rec
