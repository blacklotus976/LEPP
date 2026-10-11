// PolyNotesTap.h -- the two GraphicsInfo implementations this DLL adds.
//
//  "Polyphonic notes (soundcard guitar)"
//      Looks at the live guitar signal (the audio bus the soundcard input
//      feeds) and turns it into note events -- the same NoteEventPayload the
//      built-in note tap publishes, so a game decodes both identically. The
//      analysis runs HERE, on the GraphicsInfo worker thread: the audio
//      thread only pushes a tiny record into a queue and is never touched.
//      It matches every engine (it only needs a render call as a "tick").
//
//  "Notes (any engine)"
//      The built-in "Note events" tap without the engine restriction, so the
//      game also works when the engine is e.g. DrumEngine or a VST3.
#pragma once
#include "IGraphicsInfo.h"
#include "GraphicsPayloads.h"
#include "PolyPitch.h"
#include "Theory.h"
#include "lepp_sdk.h"
#include <atomic>
#include <chrono>
#include <cstring>

namespace wr {

inline std::atomic<float> g_sensitivity{0.65f};      // set from the game's settings

constexpr uint32_t kLevelMagic = 0x564C5257u;       // 'WRLV'
struct LevelPayload {
    uint32_t magic = kLevelMagic;
    float    rms = 0;
    float    peak = 0;
    uint32_t notes = 0;
};

constexpr uint32_t kScopeMagic = 0x504F4353u;     // 'SCOP'
struct ScopePayload { uint32_t magic = kScopeMagic; float v[96] = {}; };

class PolyNotesTap final : public IGraphicsInfo {
public:
    PolyNotesTap() { configure(48000.0f); }

protected:
    void onRecord(const TapRecord& r) override {
        if (r.n4 == 0) return;                                          // not a render call: nothing to do
        const auto now = std::chrono::steady_clock::now();
        if (now - last_ < std::chrono::milliseconds(5)) return;        // up to 200 analyses / s: as live as the render blocks allow
        last_ = now;

        if (now - lastRateCheck_ > std::chrono::milliseconds(1000)) {  // follow the engine's sample rate
            lastRateCheck_ = now;
            LeppRuntime* host = lepp_game_host();
            const int sr = host ? lepp_get_sample_rate(host) : 0;
            if (sr >= 8000 && sr != (int)rate_) configure((float)sr);
        }
        lp_.setSensitivity(g_sensitivity.load(std::memory_order_relaxed));

        const size_t F = (size_t)lp_.model().config().frame;
        if (buf_.size() < F) buf_.resize(F);
        if (lepp_bus_peek(nullptr, buf_.data(), F) < F) return;        // nothing on the bus yet

        evs_.clear();
        lp_.process(buf_.data(), evs_);                                // spectral model + YIN fast path + tracker
        for (const NoteEvent& e : evs_) {
            NoteEventPayload p{};
            const std::string name = midiToNoteName(e.midi);
            std::strncpy(p.name, name.c_str(), sizeof(p.name) - 1);
            p.isOn = e.on ? 1 : 0;
            p.velocity = e.strength;
            p.channel = 0;
            publish({ &p, sizeof(p) });
        }
        if (now - lastLevel_ > std::chrono::milliseconds(40)) {         // level meter for the UI
            lastLevel_ = now;
            LevelPayload lv; lv.rms = lp_.rms();
            float pk = 0; for (size_t i = 0; i < F; ++i) pk = std::max(pk, std::fabs(buf_[i]));
            lv.peak = pk; lv.notes = (uint32_t)lp_.detections().size();
            publish({ &lv, sizeof(lv) });
            ScopePayload sp;                                            // the waveform the game shows (newest 2016 samples -> 96 points)
            for (int i = 0; i < 96; ++i) { float a = 0; const float* q = &buf_[F - 2016 + (size_t)i * 21]; for (int k = 0; k < 21; ++k) a += q[k]; sp.v[i] = a / 21.f; }
            publish({ &sp, sizeof(sp) });
        }
    }

private:
    void configure(float fs) {
        rate_ = fs;
        PolyConfig c; c.sampleRate = fs; c.sensitivity = g_sensitivity.load();
        lp_.configure(c);
    }
    LivePoly    lp_;
    std::vector<float> buf_;
    std::vector<NoteEvent> evs_;
    float rate_ = 48000.0f;
    std::chrono::steady_clock::time_point last_{}, lastRateCheck_{}, lastLevel_{};
};

class AnyNotesTap final : public IGraphicsInfo {
protected:
    void onRecord(const TapRecord& r) override {
        if (r.s0[0] == '\0') return;                                    // not a note call
        NoteEventPayload p{};
        std::strncpy(p.name, r.s0, sizeof(p.name) - 1);
        p.isOn = r.i3 ? 1 : 0;
        p.velocity = r.f1;
        p.channel = r.i2;
        publish({ &p, sizeof(p) });
    }
};

} // namespace wr
