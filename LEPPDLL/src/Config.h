#pragma once


#include <unordered_map> 
#include <string> 
#include <vector>
#include "dr_wav.h"
#include <iostream>
#include <string>




// #define USE_SYNTHESIS_ENGINE 3 //4
// #if USE_SYNTHESIS_ENGINE == 1
//     #include "SynthesizableNote.h" 
    
//     // Synthesis Alia`ses: These MUST match the types defined in SynthesizableNote.h
//     // Assuming the main class is SynthesizableNote and the ADSR is SpectralADSREnvelope (from the previous correction)
//     using NoteInstance = NoteInstance;
//     using ADSREnvelope = ADSREnvelope;
//     using NoteInstanceType = NoteInstance;
    
//     // Data structures specific to synthesis (types defined in SynthesizableNote.h)
//     using InputNoteMap = NoteToPathMap;   // NoteName -> FilePath
//     using SampleStorage = SampleDataMap;  // NoteName -> SpectralModel
//     bool loadAndAnalyzeWAVs(
//         const InputNoteMap& noteToWavPath,
//         SampleStorage& out_spectral_data, 
//         std::unordered_map<std::string, PitchInfo>& out_pitch_map
//     );

// // --- MODE 3: SoA VOICE MANAGER (The new VoiceManager.h) ---
// #elif USE_SYNTHESIS_ENGINE == 3
//     #include "VoiceManager.h" // <--- Include the new SoA voice manager header

//     // Aliases specific to Mode 3 (SoA Voice Manager)
//     // NOTE: In this mode, the VoiceManager ITSELF manages the pool of voices.
//     // The PortAudioAPI will hold one instance of VoiceManager instead of an array of NoteInstance.
//     using NoteInstanceType = VoiceManager; 
    
//     // The SampleStorage MUST provide the data the VoiceManager constructor needs:
//     // A vector of NoteInstanceConfig structs.
//     using SampleStorage = std::vector<NoteInstanceConfig>; 
    
//     // You also need the raw map for loading, let's keep the alias for compatibility:
//     // using RawSampleDataMap = SampleDataMap;
//     using InputNoteMap = std::unordered_map<std::string, std::string>;
//     using RawWavDataMap = std::unordered_map<std::string, std::vector<float>>;
// // --- MODE 4: MAXIMILIAN SYNTH ---
// // --- MODE 4: MAXIMILIAN SYNTH ---
// #elif USE_SYNTHESIS_ENGINE == 4
//     #include "maximilian.h"
    
//     // Dummy types so GameEngine compiles seamlessly without WAVs
//     using InputNoteMap = std::unordered_map<std::string, std::string>;
//     using SampleStorage = std::unordered_map<std::string, std::vector<float>>; // Same as Mode 2 to trick GameEngine
//     using RawWavDataMap = std::unordered_map<std::string, std::vector<float>>; 
//     using NoteInstanceType = int; // Unused
// #else
//     #include "Note.h" 
//     // Sampler Aliases: These MUST match the types defined in Note.h
//     using NoteInstance = NoteInstance;
//     using ADSREnvelope = ADSREnvelope;
//     using NoteInstanceType = NoteInstance;
    
//     // Data structures specific to sample playback (types are std C++ containers)
//     using InputNoteMap = std::unordered_map<std::string, std::string>; // NoteName -> FilePath
//     using SampleStorage = std::unordered_map<std::string, std::vector<float>>; // NoteName -> Raw Audio Data
// #endif


