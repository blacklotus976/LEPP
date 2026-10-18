// WaterEffect.h
// A second ISoundEffect example — "Underwater / Bubbly". Post-render, in-place,
// source-agnostic: whatever the chain hands it (piano, EMA, guitar, live input)
// comes out submerged and goofy. Signal:
//   dry → WOBBLE (modulated delay, pitch warble) → DRIVE (gentle warmth) →
//   MURK (slow-swept resonant lowpass) → + BUBBLES (generative rising bloops,
//   rounded) → SPACE (allpass diffusion) → FLOW (slow current tremolo) → mix.
// 0-latency (no lookahead), denormal-guarded, with its own live knob panel.
#pragma once
#include "ISoundEffect.h"
#include "IVisualizable.h"
#include "AmpDsp.h"
#include <vector>
#include <array>
#include <memory>
#include <mutex>
#include <atomic>
#include <string>
#include <cstdint>

class WaterPanel;

class WaterEffect : public ISoundEffect {   // ISoundEffect already IS-A IVisualizable
public:
    WaterEffect();
    ~WaterEffect() override;

    // ─── ISoundEffect ──────────────────────────────────────────────────────────
    bool init(const std::map<std::string, std::string>& params, int sampleRate) override;
    // IVisualizable's real-init overload (1-arg): WaterEffect's screen is
    // driven through ISoundEffect::init instead, so this just forwards with a
    // sane default — "sample_rate" in params still wins if present.
    bool init(const std::map<std::string, std::string>& params) override { return init(params, 44100); }

    void process(float* buffer, size_t frameCount) override;
    void reset() override;
    const char* name() const override { return "water"; }

    // ─── IVisualizable overrides ──────────────────────────────────────────────
    bool createScreen() override;
    void destroyScreen() override;
    // isUIVisible() is already provided by IVisualizable – no extra state needed.

    // ─── UI parameter list (for the knob panel) ───────────────────────────────
    struct UIParam { const char* name; float* ptr; float lo, hi; };
    std::vector<UIParam> uiParams();
    std::map<std::string, std::string> currentSettings() const override {
        std::map<std::string, std::string> out;
        char b[64];
        for (const auto& p : const_cast<WaterEffect*>(this)->uiParams()) { sprintf_s(b, "%.9g", *p.ptr); out[p.name] = b; }
        return out;
    }

    // Mutex protects the knobs from concurrent UI/audio access.
    std::mutex        m_uiMutex;
    std::atomic<bool> m_uiDirty{false};

private:
    // ─── Params (all live-tweakable in the panel) ─────────────────────────────
    float mix        = 0.7f;    // dry/wet
    float murk       = 850.0f;  // lowpass centre (Hz) — how muffled
    float resonance  = 1.6f;    // lowpass Q (level-compensated)
    float sway       = 0.55f;   // lowpass sweep depth (0..1)
    float swayRate   = 0.28f;   // lowpass sweep rate (Hz)
    float wobble     = 0.30f;   // pitch-warble depth (0..1)
    float wobbleRate = 1.2f;    // warble LFO (Hz)
    float bubbles    = 0.35f;   // bubble amount (0..1)
    float bubbleRate = 3.0f;    // bubbles per second
    float bubbleTone = 0.5f;    // bubble pitch range (0=deep .. 1=high)
    float flow       = 0.25f;   // slow "current" volume undulation (0..1)
    float flowRate   = 0.5f;    // current LFO (Hz)
    float space      = 0.30f;   // watery diffusion / wetness (0..1)
    float drive      = 0.25f;   // gentle saturation warmth (0..1)

    // ── State ──────────────────────────────────────────────────────────────────
    double sr = 44100.0;                         // sample rate (extracted from params)

    Biquad lpL, lpR;                 // swept lowpass (coeffs updated per block)
    Biquad bubLP;                    // rounds off the bubble bus (mono)
    float  swayPhase = 0.0f, flowPhase = 0.0f, wobPhase = 0.0f;
    float  wetTrim   = 1.0f;         // Q level compensation
    float  mixSm     = 0.7f;         // mix, smoothed per sample (no zipper on the knob)
    float  inEnv     = 0.0f;         // input activity follower → gates bubbles (no bubbling in silence)

    std::vector<float> wobL, wobR;   // wobble delay lines
    int    wobPos = 0;

    struct Bubble { bool on=false; float phase=0, freq=200, target=0, amp=0,
                    decay=0.9995f; int age=0, attackLen=64; };
    std::array<Bubble, 10> pool;
    float    bubbleClock = 0.0f;
    uint32_t rng = 0x9e3779b9u;

    std::array<AllpassFV, 3> spL, spR;   // short allpass diffusers (space)

    // ─── UI panel (owned only when visible) ──────────────────────────────────
    std::unique_ptr<WaterPanel> m_panel;

    // ─── Internal helpers ──────────────────────────────────────────────────────
    inline float noise();            // white [-1,1]
    void  spawnBubble();
    void  updateModulators(int blockLen);
};