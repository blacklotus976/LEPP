// IResourceReporter.h
#pragma once
#include <cstddef>

// Optional: any component (engine, input handler, API backend, sound effect)
// can implement this to report its own live memory footprint to the control
// panel's memory-monitor tile. Detected via dynamic_cast at the panel, the
// same pattern IVisualizable already uses for IChannel — nothing is required
// to implement it, components that don't just show as "n/a" in the monitor.
class IResourceReporter {
public:
    virtual ~IResourceReporter() = default;
    virtual size_t bytesUsed() const = 0;
};
