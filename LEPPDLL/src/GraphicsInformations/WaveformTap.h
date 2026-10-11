// WaveformTap.h
// GraphicsInfo implementation for IdentityForwardEngine (raw audio
// passthrough -- no discrete note concept). Reads TapRecord positions 4/5
// (frame count + audio preview), downsamples to a small peak envelope, and
// publishes that. Ignores anything that looks like a note call (n4 == 0).
#pragma once
#include "IGraphicsInfo.h"
#include "GraphicsPayloads.h"

class WaveformTap final : public IGraphicsInfo {
protected:
    void onRecord(const TapRecord& r) override {
        if (r.n4 == 0) return; // no audio frames in this record -> not a render call, ignore
        WaveformPayload p{};
        constexpr size_t kPeaks = 32;
        p.count = static_cast<uint32_t>(kPeaks);
        for (size_t i = 0; i < kPeaks; ++i) {
            size_t a = (i * r.n4) / kPeaks;
            size_t z = ((i + 1) * r.n4) / kPeaks;
            if (z <= a) z = a + 1;
            if (z > r.n4) z = r.n4;
            float pk = 0.0f;
            for (size_t k = a; k < z; ++k) { float v = r.buf[k]; if (v < 0) v = -v; if (v > pk) pk = v; }
            p.peaks[i] = pk;
        }
        publish({ &p, sizeof(p) });
    }
};
