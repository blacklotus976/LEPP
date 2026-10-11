// lepp_sdk_internal.h -- the real definition of the opaque LeppRuntime handle,
// shared by the C ABI's implementation files. Never installed / never part of
// the public API (lepp_sdk.h only forward-declares LeppRuntime).
#pragma once
#include "Runtime.h"
#include "GraphicsCache.h"
#include <memory>
#include <string>
#include <vector>

class PedalCaptureDevice;

// One lepp::Runtime plus the out-of-band state the C ABI needs: the error
// string every setter fills on rejection (read via lepp_last_error()), the
// loop pedal device, and the last loop take / graphics blob / string results
// returned to the caller.
struct LeppRuntime {
    lepp::Runtime rt;
    std::string lastError;

    std::unique_ptr<PedalCaptureDevice> pedal;
    std::string pedalInstruction;
    std::vector<float> loopTake;
    GraphicsCache::Blob graphicsBlob;

    LeppRuntime();
    ~LeppRuntime();
};
