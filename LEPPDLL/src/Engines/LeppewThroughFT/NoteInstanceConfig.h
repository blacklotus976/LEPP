#ifndef AUDIOENGINE_NOTEINSTANCECONFIG_H
#define AUDIOENGINE_NOTEINSTANCECONFIG_H

#include <vector>
#include <string>
#include <cstddef>
#include <iostream>
#include <atomic> 

static std::atomic<size_t> next_config_id(1);

/**
 * @brief Configuration data structure for a single voice instance.
 * OWNS the memory via vector, but EXPOSES raw pointers for high-performance audio threads.
 */
struct NoteInstanceConfig {
    // 1. Memory Ownership (The "Backing Store")
    // This MUST stay here so the audio data lives as long as the config.
    std::vector<float> sample_data; 

    // 2. High-Performance Access (The "Direct Path")
    // These are what VoiceManager will use to avoid vector indirection.
    const float* sample_data_ptr = nullptr;
    size_t sample_length = 0;

    // 3. Metadata
    size_t config_id = 0;
    std::string note_name;

    NoteInstanceConfig() : config_id(0), sample_length(0), sample_data_ptr(nullptr) {}

    // Constructor handles the move and sets up the raw pointers
    NoteInstanceConfig(std::vector<float> data, const std::string& name)
        : sample_data(std::move(data)), 
          config_id(next_config_id.fetch_add(1)),
          note_name(name) 
    {
        // Set the direct access members after the data has been moved into place
        sample_length = sample_data.size();
        sample_data_ptr = sample_data.data(); 

        #if AUDIO_DEBUG_LOGGING_LOCAL
        std::cerr << "CONFIG_SET_LOG (" << config_id << "): Note '" << note_name 
                  << "' initialized. Pointer: " << (void*)sample_data_ptr 
                  << " | Size: " << sample_length << std::endl;
        #endif
    }
};

#endif