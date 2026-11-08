#include <cstring>
#include <immintrin.h>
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

    // The bridge passes the rate the device REALLY runs at; SAMPLE_RATE is only
    // the fallback (it used to be used unconditionally, so on a 48 kHz device
    // every string was tuned ~1.5 semitones off).
    sampleRate = SAMPLE_RATE;
    try { sampleRate = std::max(8000, std::stoi(get("sample_rate", std::to_string(SAMPLE_RATE)))); } catch (...) {}
    int nStrings = std::clamp(std::stoi(get("num_strings", "6")), 1, 12);

    loopGain    = std::stof(get("loop_gain",    "0.997"));
    sustainGain = std::stof(get("sustain_gain", "0.9992"));
    brightness  = std::stof(get("brightness",   "0.30"));
    pluckLevel  = std::stof(get("pluck_level",  "0.5"));
    pluckColor  = std::stof(get("pluck_color",  "0.5"));
    rehitDamp   = std::stof(get("rehit_damp",   "0.30"));
    masterVol   = std::stof(get("master_volume", "0.6"));
    softClip    = std::stof(get("soft_clip",   "0.8"));

    pluckPosition = std::clamp(std::stof(get("pluck_position", "0.22")), 0.02f, 0.5f);
    pinchAmount   = std::clamp(std::stof(get("pinch_amount", "0.97")), 0.0f, 1.0f);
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
        scratch.assign((size_t)maxN, 0.0f);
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

// ─── Retune: resize the loop, keep the energy ───────────────────────────────
void GuitarStringEngine::setFreq(GtString& s, double freq) {
    // Digital-waveguide tuning: the loop delay = sr/freq must be FRACTIONAL for
    // accurate pitch. N = floor(delay) is the buffer, the remainder goes in a
    // 1st-order allpass (tunC); ~0.5 sample is pre-subtracted for the loop
    // low-pass's own delay.
    double D = (double)sampleRate / std::max(20.0, freq) - 0.5;
    int newN = std::clamp((int)std::floor(D), 2, maxN);
    float frac = std::clamp((float)(D - newN), 0.0f, 0.999f);
    s.tunC = (1.0f - frac) / (1.0f + frac);

    if (newN != s.N) {
        // Re-sample one period of the travelling wave onto the new length,
        // starting at the read head so the wave carries on in phase. The
        // AMPLITUDE is kept as-is: a fretted string keeps its displacement.
        // (The old code multiplied by N/newN going UP and never divided coming
        // back DOWN, so every hammer-on/pull-off pair -- tapping, trills --
        // added gain until the output slammed the amp.)
        // No allocation: scratch and every string buffer are maxN long.
        const int oldN = s.N;
        for (int i = 0; i < newN; ++i) {
            const float src = (float)i * (float)oldN / (float)newN;
            const int   i0  = (int)src;
            const float fr  = src - (float)i0;
            const float a   = s.buf[(size_t)((s.pos + i0) % oldN)];
            const float b   = s.buf[(size_t)((s.pos + i0 + 1) % oldN)];
            scratch[(size_t)i] = a + fr * (b - a);
        }
        std::copy(scratch.begin(), scratch.begin() + newN, s.buf.begin());
        s.N = newN;
        s.pos = 0;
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

// ─── Pluck ────────────────────────────────────────────────────────────────────
namespace {
float rmsOf(const float* x, int n) {
    double e = 0.0;
    for (int k = 0; k < n; ++k) e += (double)x[k] * x[k];
    return (float)std::sqrt(e / std::max(1, n));
}
}

void GuitarStringEngine::pluck(const guitar::PlayEvent& ev) {
    const int idx = ev.string;
    if (idx < 0 || idx >= kMaxStrings) return;
    const double freq = std::max(20.0, (double)ev.value);

    std::lock_guard<std::mutex> lock(stringsMutex);
    ensureString(idx);                          // panel-added strings become audible
    GtString& s = strings[(size_t)idx];
    setFreq(s, freq);
    if (ev.openHz > 0.0f) s.openHz = ev.openHz;
    const int N = s.N;
    const float vel = std::clamp(ev.velocity, 0.05f, 1.0f);

    // 1. The pick lands on a ringing string: it stops most of what was there.
    if (s.active) for (int k = 0; k < N; ++k) s.buf[(size_t)k] *= rehitDamp;

    // 2. Excitation = the string's shape the instant the pick lets go: a
    //    triangle with its apex at the pick point. That shape is what gives a
    //    real pluck its comb (partials with a node at the pick point are
    //    missing: near the bridge = thin/bright, further up = round). A little
    //    pick-scrape noise, then the pick-hardness low-pass; a soft hit is
    //    darker as well as quieter.
    //    The pick point is a fraction of the VIBRATING length: the picking
    //    hand stays put while the fretting hand shortens the string.
    const float spot = ev.pickSpot > 0.0f ? ev.pickSpot : pluckPosition;
    const float lenRatio = ev.openHz > 0.0f ? (float)(freq / ev.openHz) : 1.0f;   // L / L_vibrating
    const float beta = std::clamp(spot * lenRatio, 0.02f, 0.5f);
    const int apex = std::clamp((int)std::lround(beta * N), 1, N - 1);
    const float smooth = std::clamp(pluckColor + (1.0f - vel) * 0.35f, 0.0f, 0.97f);
    float* ex = scratch.data();
    float lp = 0.0f; double mean = 0.0;
    for (int pass = 0; pass < 2; ++pass)        // 2 laps: the smoothing wraps around the loop
        for (int k = 0; k < N; ++k) {
            const float tri = k < apex ? (float)k / (float)apex : (float)(N - k) / (float)(N - apex);
            lp = (1.0f - smooth) * (tri + 0.12f * noise()) + smooth * lp;
            if (pass) { ex[k] = lp; mean += lp; }
        }
    mean /= N;
    for (int k = 0; k < N; ++k) ex[k] -= (float)mean;   // no DC: it would sit in the loop
    const float target = 0.5f * pluckLevel * vel;      // RMS of one fresh pluck
    { const float r = rmsOf(ex, N); if (r > 1e-9f) for (int k = 0; k < N; ++k) ex[k] *= target / r; }

    // 3. Add it to what is left, starting at the read head.
    for (int k = 0; k < N; ++k) s.buf[(size_t)((s.pos + k) % N)] += ex[k];

    // 4. Pinch harmonic: the thumb grazes the string at a node of harmonic n.
    //    The harmonic that squeals is the one with a node where the hand is,
    //    n ~ 1/beta -- so it moves as you fret higher, like on a real guitar.
    if (ev.pinch) {
        const int n = ev.harmonic >= 2 ? ev.harmonic : std::clamp((int)std::lround(1.0f / beta), 2, 16);
        keepHarmonic(s, n, pinchAmount);
    }

    // 5. Energy ceiling, by RMS, never boosting. Normalising the PEAK (old
    //    code) scaled the old ringing tail back UP on every hit, so fast
    //    repeated plucks kept getting louder. Now a hit is never louder than
    //    one fresh pluck (2x with "cumulative hits" on).
    {
        const float cap = cumulativeHits.load(std::memory_order_relaxed) ? 2.0f * target : 1.1f * target;
        const float r = rmsOf(s.buf.data(), N);
        if (r > cap) { const float g = cap / r; for (int k = 0; k < N; ++k) s.buf[(size_t)k] *= g; }
    }

    s.engaged = true;
    s.active  = true;
    s.lpState = 0.0f;
    s.env     = target;
    s.currentGain = sustainGain;
    s.targetGain = sustainGain;
    s.sustainCounter = 0;
    s.fretNoiseLevel = 0.0f;
}

// Keep only the partials that are multiples of n: average the period with
// itself shifted by N/n, 2N/n, ... (every other partial sums to zero over the
// n shifts). `amount` < 1 leaves a trace of the fundamental, as a real thumb does.
void GuitarStringEngine::keepHarmonic(GtString& s, int n, float amount) {
    const int N = s.N;
    if (n < 2 || N < 2 * n) return;
    const float before = rmsOf(s.buf.data(), N);
    float* out = scratch.data();
    const float step = (float)N / (float)n;
    for (int k = 0; k < N; ++k) {
        float acc = 0.0f;
        for (int j = 0; j < n; ++j) {
            float src = (float)k + step * (float)j;
            src -= (float)N * std::floor(src / (float)N);
            const int   i0 = (int)src;
            const float fr = src - (float)i0;
            const float a = s.buf[(size_t)(i0 % N)], b = s.buf[(size_t)((i0 + 1) % N)];
            acc += a + fr * (b - a);
        }
        out[k] = acc / (float)n;
    }
    for (int k = 0; k < N; ++k) s.buf[(size_t)k] = amount * out[k] + (1.0f - amount) * s.buf[(size_t)k];
    // The thumb removes energy, but a squealie is played hot: bring the RMS
    // back to the pluck's (the amp's gain does the rest, as on stage).
    const float after = rmsOf(s.buf.data(), N);
    if (after > 1e-9f) for (int k = 0; k < N; ++k) s.buf[(size_t)k] *= before / after;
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
// Plain notes (a MIDI editor channel, a keyboard): each takes the string it fits
// best, as a player would, so a chord rings on several strings.
bool GuitarStringEngine::noteOn(const std::string& noteName, std::optional<double>) {
    const double hz = noteNameToFreq(noteName);
    if (hz <= 0.0) return false;
    static const double kOpen[6] = { 82.41, 110.0, 146.83, 196.0, 246.94, 329.63 };
    int best = -1; double bestScore = 1e9;
    for (int s = 0; s < 6; ++s) {
        const double fret = 12.0 * std::log2(hz / kOpen[s]);
        const bool free = m_plainNote[s].empty();
        const double score = (fret < 0 ? 40.0 - fret : fret) + (free ? 0.0 : 100.0);
        if (score < bestScore) { bestScore = score; best = s; }
    }
    if (best < 0) return false;
    m_plainNote[best] = noteName;
    guitar::PlayEvent ev;
    ev.kind = guitar::PlayEvent::Kind::Pluck; ev.string = best; ev.value = (float)hz; ev.openHz = (float)kOpen[best];
    pluck(ev);
    return true;
}
void GuitarStringEngine::noteOff(const std::string& noteName) {
    for (int s = 0; s < 6; ++s)
        if (m_plainNote[s] == noteName) { m_plainNote[s].clear(); release(s); return; }
}

// ── rich path: a guitar::PlayEvent inside extra ──────────────────────────────
bool GuitarStringEngine::noteOn(const std::string& noteName, std::optional<double> t, const std::any& extra) {
    if (auto* ev = std::any_cast<guitar::PlayEvent>(&extra)) {
        switch (ev->kind) {
            case guitar::PlayEvent::Kind::Pluck:  pluck(*ev);  break;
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
    // Never wait on the screen or the UI: a few tries, then one silent block.
    std::unique_lock<std::mutex> lock(stringsMutex, std::defer_lock);
    bool locked = false;
    for (int i = 0; i < 2000 && !(locked = lock.try_lock()); ++i) _mm_pause();
    if (!locked) { std::memset(output, 0, frameCount * 2 * sizeof(float)); return; }
    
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
        out.push_back(GuitarStringGraphicsState{ freq, s.engaged, s.active, (double)s.openHz, s.env });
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
    ImGui::SliderFloat("Pick Spot (from bridge)", &m_engine->pluckPosition, 0.02f, 0.5f, "%.2f");
    ImGui::SliderFloat("Pinch Amount", &m_engine->pinchAmount, 0.0f, 1.0f, "%.2f");
    ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f), "Pinch harmonic: hold Space while picking (fretboard input)");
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


// ─── Raylib screen: lepp_fxui.exe "guitar" ───────────────────────────────────
bool GuitarStringEngine::createRaylibScreen() {
    using namespace fxpanel;
    std::vector<Row> rows = {
        knob("LOOP GAIN", "STRING", loopGain, 0.9f, 1.0f),
        knob("SUSTAIN", "STRING", sustainGain, 0.99f, 1.0f),
        knob("BRIGHT", "STRING", brightness, 0.0f, 1.0f),
        knob("STIFFNESS", "STRING", 0.0f, 1.0f, [this] { return stiffness; }, [this](float v) { stiffness = v; dispC = v * 0.30f; }),
        knob("DAMPING", "STRING", stringDamping, 0.0f, 0.01f),
        knob("MAX SUST", "STRING", maxSustainSeconds, 0.5f, 5.0f),
        knob("LEVEL", "PICK", pluckLevel, 0.0f, 1.0f),
        knob("COLOR", "PICK", pluckColor, 0.0f, 1.0f),
        knob("PICK SPOT", "PICK", pluckPosition, 0.02f, 0.5f),
        knob("PINCH", "PICK", pinchAmount, 0.0f, 1.0f),
        knob("RE-HIT", "PICK", rehitDamp, 0.0f, 1.0f),
        knob("VOLUME", "OUTPUT", masterVol, 0.0f, 1.0f),
        knob("SOFT CLIP", "OUTPUT", softClip, 0.0f, 1.5f),
    };
    return open(m_ui, this, "guitar", "LEPP Guitar", std::move(rows),
        [this](fxui::Shared& s) {
            auto st = graphicsStringStates();
            s.stringCount = std::min<int>((int)st.size(), fxui::kMaxStrings);
            for (int i = 0; i < s.stringCount; ++i) {
                fxui::LiveString& l = s.strings[i];
                l.hz = (float)st[(size_t)i].freqHz; l.openHz = (float)st[(size_t)i].openHz;
                l.level = st[(size_t)i].level; l.active = st[(size_t)i].active; l.engaged = st[(size_t)i].engaged;
            }
        },
        [this](const fxui::Cmd& c) {
            guitar::PlayEvent ev;
            ev.string = c.a;
            static const float kOpen[6] = { 82.41f, 110.0f, 146.83f, 196.0f, 246.94f, 329.63f };
            if (c.kind == fxui::GtrPluck) {
                ev.kind = guitar::PlayEvent::Kind::Pluck; ev.value = c.f;
                ev.openHz = (c.a >= 0 && c.a < 6) ? kOpen[c.a] : c.f;
                pluck(ev);
            } else if (c.kind == fxui::GtrRelease) release(c.a);
            else if (c.kind == fxui::GtrRetune) retune(c.a, c.f);
        });
}
