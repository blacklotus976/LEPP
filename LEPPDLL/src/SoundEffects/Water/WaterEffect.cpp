#undef UNICODE
#undef _UNICODE

#include "WaterEffect.h"
#include "Win32Panel.h"
#include <cmath>
#include <algorithm>
#include <cstdio>
using std::min;
using std::max;

// ── DJMode-style live panel (immediate-mode knobs, grouped) ───────────────────
class WaterPanel : public Win32Panel {
public:
    explicit WaterPanel(WaterEffect* w) : m_w(w) {}
protected:
    void onPaint(HDC dc, int W, int H) {
        fillRect(dc, 8, 8, W - 8, 36, RGB(8, 26, 40));
        frameRect(dc, 8, 8, W - 8, 36, RGB(0, 150, 190));
        text(dc, 16, 14, "W A T E R   —   underwater / bubbly", RGB(120, 235, 255), 16, FW_BOLD);

        auto ps = m_w->uiParams();
        // group headers by index range (mix; murk/res/sway/sway_rate; wobble..;
        // bubbles..; flow..; space; drive)
        const int cols = 5, kr = 22, colW = (W - 32) / cols, rowH = 84;
        int gx = 16, gy = 62, col = 0;
        for (size_t i = 0; i < ps.size(); ++i) {
            int cx = gx + col*colW + colW/2, cy = gy + kr;
            float v = *ps[i].ptr;
            if (knob(dc, cx, cy, kr, ps[i].name, v, ps[i].lo, ps[i].hi, (int)i, true, RGB(60,205,240))) {
                std::lock_guard<std::mutex> lk(m_w->m_uiMutex);
                *ps[i].ptr = v; m_w->m_uiDirty.store(true);
            }
            if (++col >= cols) { col = 0; gy += rowH; }
        }
        text(dc, 16, H - 22,
             "drag knobs  |  bubbles are generative (not from the source)  |  lovely on piano",
             RGB(70, 115, 135), 12);
    }
    void onClose()  {
        if (m_w) m_w->onScreenClosed();   // Tell IVisualizable the panel closed
    }

    private:
    WaterEffect* m_w;
};

// ═════════════════════════════════════════════════════════════════════════════

WaterEffect::WaterEffect()  = default;
WaterEffect::~WaterEffect() = default;

inline float WaterEffect::noise() {
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (float)((int32_t)rng) / 2147483648.0f;   // [-1,1]
}

std::vector<WaterEffect::UIParam> WaterEffect::uiParams() {
    return {
        {"mix",         &mix,        0.0f, 1.0f},
        {"murk",        &murk,     200.0f, 5000.0f},
        {"resonance",   &resonance,  0.5f, 6.0f},
        {"sway",        &sway,       0.0f, 1.0f},
        {"sway_rate",   &swayRate,   0.03f,3.0f},
        {"wobble",      &wobble,     0.0f, 1.0f},
        {"wobble_rate", &wobbleRate, 0.1f, 6.0f},
        {"bubbles",     &bubbles,    0.0f, 1.0f},
        {"bubble_rate", &bubbleRate, 0.3f, 12.0f},
        {"bubble_tone", &bubbleTone, 0.0f, 1.0f},
        {"flow",        &flow,       0.0f, 1.0f},
        {"flow_rate",   &flowRate,   0.05f,2.0f},
        {"space",       &space,      0.0f, 1.0f},
        {"drive",       &drive,      0.0f, 1.0f},
    };
}

bool WaterEffect::init(const std::map<std::string, std::string>& p, int sampleRate) {
    auto get = [&](const std::string& k, const std::string& d) {
        auto it = p.find(k);
        return (it != p.end()) ? it->second : d;
    };

    // 1. Extract sample rate: prefer an explicit override in params, else use
    //    the host-provided sampleRate (matches ISoundEffect's contract).
    auto srIt = p.find("sample_rate");
    sr = (srIt != p.end()) ? std::stod(srIt->second) : (double)sampleRate;

    // 2. Load parameters
    mix        = std::clamp(std::stof(get("mix",        "0.7")),  0.0f, 1.0f);
    murk       = std::clamp(std::stof(get("murk",       get("cutoff","850"))), 200.0f, 5000.0f);
    resonance  = std::clamp(std::stof(get("resonance",  "1.6")),  0.5f, 6.0f);
    sway       = std::clamp(std::stof(get("sway",       get("depth","0.55"))), 0.0f, 1.0f);
    swayRate   = std::clamp(std::stof(get("sway_rate",  get("rate","0.28"))),  0.03f, 3.0f);
    wobble     = std::clamp(std::stof(get("wobble",     "0.30")), 0.0f, 1.0f);
    wobbleRate = std::clamp(std::stof(get("wobble_rate","1.2")),  0.1f, 6.0f);
    bubbles    = std::clamp(std::stof(get("bubbles",    "0.35")), 0.0f, 1.0f);
    bubbleRate = std::clamp(std::stof(get("bubble_rate","3.0")),  0.3f, 12.0f);
    bubbleTone = std::clamp(std::stof(get("bubble_tone","0.5")),  0.0f, 1.0f);
    flow       = std::clamp(std::stof(get("flow",       "0.25")), 0.0f, 1.0f);
    flowRate   = std::clamp(std::stof(get("flow_rate",  "0.5")),  0.05f, 2.0f);
    space      = std::clamp(std::stof(get("space",      "0.30")), 0.0f, 1.0f);
    drive      = std::clamp(std::stof(get("drive",      "0.25")), 0.0f, 1.0f);

    // 3. Allocate delay lines and filters
    wobL.assign((size_t)(sr * 0.055) + 4, 0.0f);
    wobR.assign((size_t)(sr * 0.055) + 4, 0.0f);
    const double aT[3] = { 0.0131, 0.0197, 0.0353 };
    for (int i = 0; i < 3; ++i) {
        spL[i].setSize((int)(sr * aT[i]));           spL[i].feedback = 0.6f;
        spR[i].setSize((int)(sr * (aT[i]+0.0021)));  spR[i].feedback = 0.6f;
    }
    lpL = Biquad::lowpass(sr, murk, resonance);
    lpR = Biquad::lowpass(sr, murk, resonance);
    bubLP = Biquad::lowpass(sr, 1600.0, 0.9);
    reset();

    return true;   // Panel is NOT created here – done by IVisualizable
}

void WaterEffect::reset() {
    lpL.reset(); lpR.reset(); bubLP.reset();
    std::fill(wobL.begin(), wobL.end(), 0.0f);
    std::fill(wobR.begin(), wobR.end(), 0.0f);
    wobPos = 0; wobPhase = swayPhase = flowPhase = 0.0f; bubbleClock = 0.0f; mixSm = mix;
    for (auto& b : pool) b.on = false;
    for (auto& a : spL) a.reset(); for (auto& a : spR) a.reset();
}


bool WaterEffect::createScreen() {
    if (m_panel) return false;   // already open
    m_panel = std::make_unique<WaterPanel>(this);
    m_panel->start("LEPP - Water", 620, 380);
    return true;
}

void WaterEffect::destroyScreen() {
    if (m_panel) {
        m_panel->stop();
        m_panel.reset();
    }
}


void WaterEffect::spawnBubble() {
    for (auto& b : pool) {
        if (b.on) continue;
        b.on    = true;
        b.phase = 0.0f;
        b.age   = 0;
        float centre = 110.0f + 520.0f * bubbleTone;               // tone → pitch centre
        b.freq  = centre * (0.7f + 0.6f * (0.5f + 0.5f * noise())); // ±30%
        b.target= bubbles * (0.12f + 0.10f * (0.5f + 0.5f * noise()));
        b.amp   = 0.0f;
        b.attackLen = (int)(sr * 0.004f);                          // ~4 ms attack (no click)
        float durs = 0.09f + 0.11f * (0.5f + 0.5f * noise());      // 90-200 ms life
        b.decay = std::exp(-1.0f / (durs * (float)sr));
        return;
    }
}

void WaterEffect::updateModulators(int blockLen) {
    // Advance the slow LFOs once per block; rebuild the swept LP COEFFS (keep state).
    swayPhase += 2.0f*(float)AMPDSP_PI * swayRate * (float)blockLen / (float)sr;
    if (swayPhase > 2*(float)AMPDSP_PI) swayPhase -= 2*(float)AMPDSP_PI;
    flowPhase += 2.0f*(float)AMPDSP_PI * flowRate * (float)blockLen / (float)sr;
    if (flowPhase > 2*(float)AMPDSP_PI) flowPhase -= 2*(float)AMPDSP_PI;

    float c = murk * (1.0f + sway * 0.7f * std::sin(swayPhase));
    c = std::clamp(c, 120.0f, (float)sr * 0.45f);
    Biquad t = Biquad::lowpass(sr, c, resonance);
    lpL.b0=t.b0; lpL.b1=t.b1; lpL.b2=t.b2; lpL.a1=t.a1; lpL.a2=t.a2;
    lpR.b0=t.b0; lpR.b1=t.b1; lpR.b2=t.b2; lpR.a1=t.a1; lpR.a2=t.a2;
    wetTrim = 1.0f / std::sqrt(std::max(1.0f, resonance));   // keep level steady vs Q
}

void WaterEffect::process(float* buffer, size_t frameCount) {
    ampEnableFTZ();
    m_uiDirty.store(false, std::memory_order_relaxed);

    const int   wsz      = (int)wobL.size();
    const float wobBase  = (float)(sr * 0.028);                 // 28 ms centre
    const float wobSwing = wobble * (float)(sr * 0.010);        // up to ±10 ms
    const float wobInc   = 2.0f*(float)AMPDSP_PI * wobbleRate / (float)sr;
    const float spawnEvery = (float)sr / max(0.3f, bubbleRate);
    const float drv      = 1.0f + drive * 3.0f;                 // saturation amount
    const float drvNorm  = 1.0f / std::tanh(drv);
    const float mixSmK   = 1.0f - std::exp(-1.0f / (0.020f * (float)sr));   // ~20 ms mix glide

    // The sweep and the tremolo advance every kModStep samples, not once per
    // host block: at a 2048-frame block (43 ms) they moved in audible stairs
    // and the tremolo gain jumped at every block boundary.
    constexpr size_t kModStep = 32;
    for (size_t s0 = 0; s0 < frameCount; s0 += kModStep) {
    const size_t s1 = std::min(frameCount, s0 + kModStep);
    updateModulators((int)(s1 - s0));
    // slow current tremolo depth
    const float flowG    = 1.0f - flow * (0.5f - 0.5f * std::sin(flowPhase));

    for (size_t i = s0; i < s1; ++i) {
        mixSm += mixSmK * (mix - mixSm);
        float dryL = buffer[2*i], dryR = buffer[2*i+1];

        // ── Input activity follower (fast attack, slow release) ──────────────
        //    Gates the GENERATIVE bubbles so the effect is silent when you're not
        //    playing — no more bubbling into dead air. (The muffle/wobble/space
        //    already follow the dry signal, so they're naturally silent too.)
        float lvl = max(std::fabs(dryL), std::fabs(dryR));
        inEnv += (lvl > inEnv ? 0.35f : 0.0006f) * (lvl - inEnv);
        float gate = std::clamp(inEnv * 16.0f, 0.0f, 1.0f);

        // ── Wobble (fractional modulated delay → pitch warble) ───────────────
        wobPhase += wobInc; if (wobPhase > 2*(float)AMPDSP_PI) wobPhase -= 2*(float)AMPDSP_PI;
        float dd = wobBase + wobSwing * std::sin(wobPhase);
        int   di = (int)dd; float fr = dd - (float)di;
        int   r0 = (wobPos - di     + wsz) % wsz;
        int   r1 = (wobPos - di - 1 + wsz) % wsz;
        float wL = wobL[(size_t)r0]*(1.0f-fr) + wobL[(size_t)r1]*fr;
        float wR = wobR[(size_t)r0]*(1.0f-fr) + wobR[(size_t)r1]*fr;
        wobL[(size_t)wobPos] = dryL; wobR[(size_t)wobPos] = dryR;
        wobPos = (wobPos + 1) % wsz;

        // ── Gentle drive (warmth) ────────────────────────────────────────────
        if (drive > 0.001f) { wL = std::tanh(wL*drv)*drvNorm; wR = std::tanh(wR*drv)*drvNorm; }

        // ── Murk (swept resonant lowpass, level-compensated) ─────────────────
        float mL = lpL.process(wL) * wetTrim;
        float mR = lpR.process(wR) * wetTrim;

        // ── Bubbles (generative rising bloops — only while there's input) ────
        if (bubbles > 0.001f && gate > 0.05f) {
            if ((bubbleClock -= 1.0f) <= 0.0f) {
                bubbleClock = spawnEvery * (0.55f + 0.9f * (0.5f + 0.5f * noise()));
                spawnBubble();
            }
        }
        float bub = 0.0f;
        for (auto& b : pool) {
            if (!b.on) continue;
            b.phase += 2.0f*(float)AMPDSP_PI * b.freq / (float)sr;
            b.freq  *= 1.00010f;                       // pitch rises modestly → "bloop"
            if (b.age < b.attackLen) b.amp = b.target * ((float)b.age / (float)b.attackLen);
            else                      b.amp *= b.decay;
            ++b.age;
            bub += b.amp * std::sin(b.phase);
            if (b.age > b.attackLen && b.amp < 1e-4f) b.on = false;
        }
        bub = bubLP.process(bub) * gate;               // round off + fade with activity
        mL += bub; mR += bub;

        // ── Space (watery diffusion) ─────────────────────────────────────────
        if (space > 0.001f) {
            float sL = spL[2].process(spL[1].process(spL[0].process(mL)));
            float sR = spR[2].process(spR[1].process(spR[0].process(mR)));
            mL = mL * (1.0f - space*0.45f) + sL * (space*0.55f);
            mR = mR * (1.0f - space*0.45f) + sR * (space*0.55f);
        }

        // ── Flow (slow current tremolo) + mix ─────────────────────────────────
        mL *= flowG; mR *= flowG;
        buffer[2*i]   = std::clamp(dryL*(1.0f-mixSm) + mL*mixSm, -1.0f, 1.0f);
        buffer[2*i+1] = std::clamp(dryR*(1.0f-mixSm) + mR*mixSm, -1.0f, 1.0f);
    }
    }
}
