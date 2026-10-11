#include "GuitarStringEngine.h"
#include "GuitarProtocol.h"
#include "ENGINES_PARAMS.h"
#include <cmath>
#include <algorithm>
#include <cctype>
#include <iostream>

// ── fast white noise (xorshift → [-1,1]) ─────────────────────────────────────
inline float GuitarStringEngine::noise() {
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return (float)((int32_t)rng) / 2147483648.0f;
}

double GuitarStringEngine::noteNameToFreq(const std::string& name) {
    std::string clean = name;
    if (clean.rfind("note_", 0) == 0) clean = clean.substr(5);
    if (clean.empty()) return 110.0;
    char p = (char)std::toupper((unsigned char)clean[0]);
    int pc = 0;
    switch (p) {
        case 'C': pc=0; break; case 'D': pc=2; break; case 'E': pc=4; break;
        case 'F': pc=5; break; case 'G': pc=7; break; case 'A': pc=9; break;
        case 'B': pc=11; break; default: return 110.0;
    }
    size_t idx = 1;
    if (clean.size() > idx && clean[idx] == '#') { ++pc; ++idx; }
    else if (clean.size() > idx && clean[idx] == 'b') { --pc; ++idx; }
    int oct = 4;
    try { if (idx < clean.size()) oct = std::stoi(clean.substr(idx)); } catch (...) {}
    int midi = (oct + 1) * 12 + pc;
    return 440.0 * std::pow(2.0, (midi - 69) / 12.0);
}

bool GuitarStringEngine::init(const std::map<std::string, std::string>& params) {
    auto get = [&](const std::string& k, const std::string& d) {
        auto it = params.find(k);
        return (it != params.end()) ? it->second : d;
    };

    sampleRate = SAMPLE_RATE;
    int nStrings = std::clamp(std::stoi(get("num_strings", "6")), 1, 12);

    loopGain    = std::stof(get("loop_gain",    "0.997"));
    sustainGain = std::stof(get("sustain_gain", "0.9992"));
    brightness  = std::stof(get("brightness",   "0.30"));
    pluckLevel  = std::stof(get("pluck_level",  "0.5"));
    pluckColor  = std::stof(get("pluck_color",  "0.5"));
    rehitDamp   = std::stof(get("rehit_damp",   "0.30"));
    masterVol   = std::stof(get("master_volume", "0.6"));
    softClip    = std::stof(get("soft_clip",   "0.8"));

    pluckPosition = std::stof(get("pluck_position", "0.3"));
    fretNoiseAmplitude = std::stof(get("fret_noise_amplitude", "0.02"));
    stringDamping = std::stof(get("string_damping", "0.001"));
    maxSustainSeconds = std::stof(get("max_sustain_seconds", "2.0"));
    gainSmoothing = std::stof(get("gain_smoothing", "0.01"));
    stiffness = std::clamp(std::stof(get("stiffness", "0.0")), 0.0f, 1.0f);
    dispC = stiffness * 0.30f;

    double minFreq = std::stod(get("min_freq_hz", "40.0"));
    maxN = std::max(64, (int)std::ceil((double)sampleRate / std::max(20.0, minFreq)) + 2);

    {
        std::lock_guard<std::mutex> lock(stringsMutex);
        strings.assign((size_t)nStrings, GtString{});
        for (auto& s : strings) {
            s.buf.assign((size_t)maxN, 0.0f);
            s.N = std::min(maxN, 256);
            s.currentGain = loopGain;
            s.targetGain = loopGain;
        }
    }

    std::cout << "[GuitarStringEngine] " << nStrings << " string(s), sr=" << sampleRate
              << ", maxN=" << maxN << "\n";
    return true;
}

// ─── FIXED: Buffer stretching on retune ──────────────────────────────────────
void GuitarStringEngine::setFreq(GtString& s, double freq) {
    // Digital-waveguide tuning done RIGHT: the loop delay = sr/freq must be
    // FRACTIONAL for accurate pitch. An integer delay line quantises pitch (up to
    // tens of cents sharp/flat at high frets). We take N = floor(delay) for the
    // buffer and put the fractional remainder in a 1st-order allpass (tunC), and
    // pre-subtract ~0.5 sample for the loop low-pass's own delay.
    double D = (double)sampleRate / std::max(20.0, freq) - 0.5;
    int newN = std::clamp((int)std::floor(D), 2, maxN);
    float frac = std::clamp((float)(D - newN), 0.0f, 0.999f);
    s.tunC = (1.0f - frac) / (1.0f + frac);

    if (newN != s.N) {
        if (newN > s.N) {
            // ─── Stretch the buffer (lower pitch) ────────────────────────
            // When going to a lower pitch, we need to stretch the waveform
            // to fill the longer delay line. Linear interpolation.
            std::vector<float> newBuf((size_t)newN, 0.0f);
            for (int i = 0; i < newN; ++i) {
                float srcPos = (float)i * (float)s.N / (float)newN;
                int idx = (int)srcPos;
                float frac = srcPos - idx;
                int next = (idx + 1) % s.N;
                newBuf[(size_t)i] = s.buf[(size_t)idx] * (1.0f - frac) + 
                                    s.buf[(size_t)next] * frac;
            }
            s.buf = std::move(newBuf);
        } else {
            // ─── Compress the buffer (higher pitch) ──────────────────────
            // When going to a higher pitch, we need to compress the waveform.
            // The energy is concentrated into fewer samples (higher amplitude).
            std::vector<float> newBuf((size_t)newN, 0.0f);
            float stretch = (float)s.N / (float)newN;
            for (int i = 0; i < newN; ++i) {
                float srcPos = (float)i * stretch;
                int idx = (int)srcPos;
                float frac = srcPos - idx;
                int next = (idx + 1) % s.N;
                newBuf[(size_t)i] = (s.buf[(size_t)idx] * (1.0f - frac) + 
                                    s.buf[(size_t)next] * frac) * stretch;
            }
            s.buf = std::move(newBuf);
        }
        s.N = newN;
        if (s.pos >= s.N) s.pos %= s.N;
    }
}

// Grow the voice bank so a string ADDED live in the fretboard panel (index ≥ the
// initially-configured count) actually has a delay loop to sound in — without
// this, pluck(idx) fell off the end and the new string was silent. Lock held.
void GuitarStringEngine::ensureString(int idx) {
    if (idx < (int)strings.size()) return;
    size_t old = strings.size();
    strings.resize((size_t)idx + 1);
    for (size_t i = old; i < strings.size(); ++i) {
        strings[i].buf.assign((size_t)maxN, 0.0f);
        strings[i].N = std::min(maxN, 256);
        strings[i].currentGain = loopGain;
        strings[i].targetGain  = loopGain;
    }
}

// ─── FIXED: Pluck with position and better excitation ───────────────────────
void GuitarStringEngine::pluck(int idx, double freq) {
    if (idx < 0 || idx >= kMaxStrings) return;

    std::lock_guard<std::mutex> lock(stringsMutex);
    ensureString(idx);                          // ← panel-added strings become audible
    GtString& s = strings[(size_t)idx];
    setFreq(s, freq);

    if (s.active) {
        // re-strike a ringing string: brief damp (the pick contact "chnk")
        for (int k = 0; k < s.N; ++k) s.buf[(size_t)k] *= rehitDamp;
    }

    // ─── Pluck excitation with position ──────────────────────────────────
    // Position affects the harmonic content: near bridge = brighter,
    // near neck = warmer/smoother.
    int pluckPos = (int)(pluckPosition * s.N);
    pluckPos = std::clamp(pluckPos, 0, s.N - 1);

    // Low-pass filtered noise burst with position-dependent envelope
    float lp = 0.0f;

    // Create a position-dependent excitation (gaussian shape)
    for (int k = 0; k < s.N; ++k) {
        float nz = noise();
        lp = (1.0f - pluckColor) * nz + pluckColor * lp;

        // Distance from pluck position with gaussian falloff
        float dist = (float)(k - pluckPos) / (s.N * 0.08f);
        float envelope = std::exp(-dist * dist);

        float excitation = pluckLevel * lp * envelope;
        s.buf[(size_t)k] += excitation;
    }

    // ─── Anti-runaway energy management (STRINGS ONLY; frets never do this) ──
    // Without a ceiling, hammering a string keeps ADDING bursts and the loop
    // just gets louder and louder until it clips harshly. Measure the loop peak
    // and either normalise every strike to the same level (no build-up) or, when
    // "cumulative hit" is on, allow build-up but hard-cap it.
    {
        float peak = 0.0f;
        for (int k = 0; k < s.N; ++k) peak = std::max(peak, std::fabs(s.buf[(size_t)k]));
        if (peak > 1e-6f) {
            if (!cumulativeHits.load(std::memory_order_relaxed)) {
                float g = pluckLevel / peak;                     // same loudness each hit
                for (int k = 0; k < s.N; ++k) s.buf[(size_t)k] *= g;
            } else {
                const float ceilLevel = pluckLevel * 3.0f;       // build-up allowed, capped
                if (peak > ceilLevel) {
                    float g = ceilLevel / peak;
                    for (int k = 0; k < s.N; ++k) s.buf[(size_t)k] *= g;
                }
            }
        }
    }

    s.engaged = true;
    s.active  = true;
    s.lpState = 0.0f;
    s.env     = pluckLevel * 0.5f;
    s.currentGain = sustainGain;
    s.targetGain = sustainGain;
    s.sustainCounter = 0;
    s.fretNoiseLevel = 0.0f;
}

void GuitarStringEngine::release(int idx) {
    if (idx < 0 || idx >= (int)strings.size()) return;
    std::lock_guard<std::mutex> lock(stringsMutex);
    GtString& s = strings[(size_t)idx];
    s.engaged = false;
    s.targetGain = loopGain;
}

void GuitarStringEngine::retune(int idx, double freq) {
    if (idx < 0 || idx >= kMaxStrings) return;

    std::lock_guard<std::mutex> lock(stringsMutex);
    ensureString(idx);
    GtString& s = strings[(size_t)idx];
    
    // ─── Fret noise (contact click) ──────────────────────────────────────
    // When changing pitch, add a tiny impulse to simulate the finger/fret contact
    if (s.active) {
        float noiseAmount = fretNoiseAmplitude * (1.0f - s.env);
        s.buf[(size_t)s.pos] += noiseAmount * noise();
        // Also add a tiny high-frequency click
        if (s.N > 10) {
            s.buf[(size_t)((s.pos + 1) % s.N)] += noiseAmount * 0.5f * noise();
            s.buf[(size_t)((s.pos + 2) % s.N)] += noiseAmount * 0.25f * noise();
        }
    }
    
    setFreq(s, freq);
}

// ─── FIXED: Tick with smooth gain and frequency-dependent damping ───────────
float GuitarStringEngine::tick(GtString& s) {
    if (!s.active) return 0.0f;

    float out = s.buf[(size_t)s.pos];

    // loop low-pass: high harmonics decay faster (the "ting → mmm")
    s.lpState = (1.0f - brightness) * out + brightness * s.lpState;

    // ─── Smooth gain transition ──────────────────────────────────────────
    // Gradually move currentGain toward targetGain (prevents abrupt changes)
    s.currentGain += gainSmoothing * (s.targetGain - s.currentGain);
    float gain = s.currentGain;
    
    // ─── Frequency-dependent damping (FIXED direction) ───────────────────
    // High notes = SHORT delay line (small N) and should decay a touch faster,
    // like a real guitar (thin high strings die sooner than thick low ones).
    // Old code used N/maxN, which is LARGE for LOW notes → it damped the bass
    // hardest, backwards. Correct sense: (1 - N/maxN) is large for high notes.
    float freqFactor = 1.0f - (float)s.N / (float)maxN;   // ~0 low freq, ~1 high freq
    float dampingLoss = stringDamping * freqFactor * freqFactor;
    gain = gain * (1.0f - dampingLoss);
    
    // ─── Max sustain timer ──────────────────────────────────────────────
    if (s.engaged) {
        s.sustainCounter++;
        int maxSustainSamples = (int)(maxSustainSeconds * sampleRate);
        if (s.sustainCounter > maxSustainSamples) {
            s.engaged = false;
            s.targetGain = loopGain;
        }
    }

    float fed = gain * s.lpState;

    // ─── Fractional-delay TUNING allpass (accurate pitch, in the loop) ───
    { float y = s.tunC * fed + s.tunX - s.tunC * s.tunY; s.tunX = fed; s.tunY = y; fed = y; }
    // ─── DISPERSION allpass → string stiffness / inharmonic partials ─────
    //     Bypassed when stiffness==0 (dispC==0) so the default string is the
    //     ideal harmonic one you already have.
    if (dispC != 0.0f) { float y = dispC * fed + s.dispX - dispC * s.dispY; s.dispX = fed; s.dispY = y; fed = y; }

    s.buf[(size_t)s.pos] = fed;
    s.pos = (s.pos + 1) % s.N;

    // cheap envelope follower → auto-deactivate a fully-decayed, released string
    float a = std::fabs(out);
    s.env += 0.001f * (a - s.env);
    if (!s.engaged && s.env < 1e-4f) s.active = false;

    return out;
}

// ─── NEW: Mute all strings ───────────────────────────────────────────────────
void GuitarStringEngine::muteAll() {
    std::lock_guard<std::mutex> lock(stringsMutex);
    for (auto& s : strings) {
        s.active = false;
        s.engaged = false;
        std::fill(s.buf.begin(), s.buf.end(), 0.0f);
        s.env = 0.0f;
    }
}

// ── plain note path: IGNORED ─────────────────────────────────────────────────
// The guitar engine deliberately does NOT respond to plain note-name events
// (piano keys / MIDI). It only reacts to guitar::PlayEvent payloads delivered
// via the std::any overrides below — i.e. only when paired with the
// GuitarFretboardInput mode. So selecting a piano keyboard does nothing here.
bool GuitarStringEngine::noteOn(const std::string&, std::optional<double>) { return true; }
void GuitarStringEngine::noteOff(const std::string&) {}

// ── rich path: a guitar::PlayEvent inside extra ──────────────────────────────
bool GuitarStringEngine::noteOn(const std::string& noteName, std::optional<double> t, const std::any& extra) {
    if (auto* ev = std::any_cast<guitar::PlayEvent>(&extra)) {
        switch (ev->kind) {
            case guitar::PlayEvent::Kind::Pluck:  pluck(ev->string, ev->value);  break;
            case guitar::PlayEvent::Kind::Retune: retune(ev->string, ev->value); break;
            case guitar::PlayEvent::Kind::SetCumulative:
                cumulativeHits.store(ev->value != 0.0f, std::memory_order_relaxed);
                break;
            default: break;
        }
        return true;
    }
    return noteOn(noteName, t);   // unknown payload → graceful fallback
}

void GuitarStringEngine::noteOff(const std::string& noteName, const std::any& extra) {
    if (auto* ev = std::any_cast<guitar::PlayEvent>(&extra)) {
        if (ev->kind == guitar::PlayEvent::Kind::Pluck) release(ev->string);
        return;
    }
    noteOff(noteName);
}

void GuitarStringEngine::renderBuffer(float* output, size_t frameCount, long long) {
    std::lock_guard<std::mutex> lock(stringsMutex);
    
    for (size_t i = 0; i < frameCount; ++i) {
        float mix = 0.0f;
        for (auto& s : strings) mix += tick(s);

        float x = mix * masterVol;
        x = x / (1.0f + std::fabs(x) * softClip);     // soft saturation
        x = std::clamp(x, -1.0f, 1.0f);

        output[2 * i]     = x;     // stereo interleaved
        output[2 * i + 1] = x;
    }
}

void GuitarStringEngine::shutdown() {
    std::lock_guard<std::mutex> lock(stringsMutex);
    strings.clear();
}

std::vector<GuitarStringGraphicsState> GuitarStringEngine::graphicsStringStates() const {
    std::vector<GuitarStringGraphicsState> out;
    std::lock_guard<std::mutex> lock(stringsMutex);
    out.reserve(strings.size());
    for (auto& s : strings) {
        // freq isn't stored directly -- it lives in the delay-line length
        // (N samples per period), same relationship setFreq() uses in
        // reverse (sampleRate / freq -> N).
        double freq = (s.N > 0) ? (double)sampleRate / (double)s.N : 0.0;
        out.push_back(GuitarStringGraphicsState{ freq, s.engaged, s.active });
    }
    return out;
}






// ─── Custom panel implementation ─────────────────────────────────────────────

void GuitarStringPanel::onFrame(ImGuiIO&, int W, int H) {
    // ─── Top‑right: Channel Settings button (matches amp style) ────────────
    ImGui::SetCursorPos(ImVec2(ImGui::GetWindowWidth() - 180, 10));
    if (ImGui::Button("Channel Settings", ImVec2(160, 24))) {
        m_engine->toggleChannelUI();
    }

    // ─── Main content ────────────────────────────────────────────────────────
    ImGui::TextColored(ImVec4(0.8f, 0.7f, 0.5f, 1.0f), "GUITAR STRING ENGINE");
    ImGui::Separator();

    // ─── String parameters ──────────────────────────────────────────────────
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("String Parameters");
    ImGui::PopStyleColor();
    ImGui::Separator();

    ImGui::SliderFloat("Loop Gain", &m_engine->loopGain, 0.9f, 1.0f, "%.4f");
    ImGui::SliderFloat("Sustain Gain", &m_engine->sustainGain, 0.99f, 1.0f, "%.4f");
    ImGui::SliderFloat("Brightness", &m_engine->brightness, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Stiffness", &m_engine->stiffness, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("String Damping", &m_engine->stringDamping, 0.0f, 0.01f, "%.4f", 1.0f);
    ImGui::SliderFloat("Max Sustain (s)", &m_engine->maxSustainSeconds, 0.5f, 5.0f, "%.1f");

    // ─── Excitation ──────────────────────────────────────────────────────────
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("Excitation");
    ImGui::PopStyleColor();
    ImGui::Separator();

    ImGui::SliderFloat("Pluck Level", &m_engine->pluckLevel, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Pluck Color", &m_engine->pluckColor, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Pluck Position", &m_engine->pluckPosition, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Rehit Damp", &m_engine->rehitDamp, 0.0f, 1.0f, "%.2f");

    // ─── Output ──────────────────────────────────────────────────────────────
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.8f, 0.7f, 0.5f, 1.0f));
    ImGui::Text("Output");
    ImGui::PopStyleColor();
    ImGui::Separator();

    ImGui::SliderFloat("Master Volume", &m_engine->masterVol, 0.0f, 1.0f, "%.2f");
    ImGui::SliderFloat("Soft Clip", &m_engine->softClip, 0.0f, 1.5f, "%.2f");

    // ─── Info ─────────────────────────────────────────────────────────────────
    ImGui::Spacing();
    ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f),
                       "GuitarStringEngine – physical waveguide model");
    ImGui::TextColored(ImVec4(0.4f, 0.4f, 0.4f, 1.0f),
                       "String count: %d", (int)m_engine->strings.size());
}

// ─── Engine overrides ─────────────────────────────────────────────────────────

bool GuitarStringEngine::createScreen() {
    if (!m_panel) {
        m_panel = std::make_unique<GuitarStringPanel>(this);
        m_panel->start("Guitar String Engine", 500, 600);
    }
    return true;   // we have a custom screen
}

void GuitarStringEngine::destroyScreen() {
    if (m_panel) {
        m_panel->stop();
        m_panel.reset();
    }
}

void GuitarStringEngine::drawCustomChannelUI() {
    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.6f, 1.0f),
                       "Channel settings are not supported for GuitarStringEngine.");
    ImGui::Text("This engine operates as a single monophonic instrument.");
}
