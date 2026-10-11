// PolyPitch.cpp
#include "PolyPitch.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace wr {

static constexpr float kPi = 3.14159265358979f;
static constexpr int   kBinsPerSemi = 3;        // log-frequency resolution of the dictionary
static constexpr int   kBaseMidi = 24;          // bin 0 = C1
static constexpr int   kTopMidi  = 120;
static constexpr int   kHarmonics = 12;

PolyPitch::PolyPitch(const PolyConfig& c) {
    for (float& p : prior_) p = 1.0f;
    configure(c);
}

void PolyPitch::setPreferred(const std::vector<int>& midi) {
    for (float& p : prior_) p = 1.0f;
    for (int m : midi) {
        if (m < 0 || m > 127) continue;
        for (int k = m % 12; k < 128; k += 12) prior_[k] = std::min(prior_[k], 0.85f);   // same pitch class, other octave
    }
    for (int m : midi) if (m >= 0 && m < 128) prior_[m] = 1.3f;                           // the octave that was already sounding
}

// Coordinate in the log-frequency bin space (fractional).
static inline float binCoord(float hz) {
    return ((12.0f * std::log2(hz / 440.0f) + 69.0f) - (float)kBaseMidi) * (float)kBinsPerSemi;
}

void PolyPitch::configure(const PolyConfig& c) {
    cfg_ = c;
    int n = 1; while (n < cfg_.fftSize) n <<= 1;
    cfg_.fftSize = n;
    if (cfg_.frame > n) cfg_.frame = n;
    const int F = cfg_.frame;
    win_.resize((size_t)F);
    winSum_ = 0;
    for (int i = 0; i < F; ++i) {
        // Hann skewed so its peak sits at 62% of the frame: the newest samples count
        // far more than in a symmetric window, which is what cuts the onset delay.
        const float u = (float)i / (float)(F - 1);
        const float sk = std::sin(kPi * std::pow(u, 1.45f));
        win_[(size_t)i] = sk * sk;
        winSum_ += win_[(size_t)i];
    }
    re_.assign((size_t)n, 0.f);
    im_.assign((size_t)n, 0.f);
    mag_.assign((size_t)n / 2 + 1, 0.f);
    cosT_.resize((size_t)n / 2);
    sinT_.resize((size_t)n / 2);
    for (int i = 0; i < n / 2; ++i) {
        cosT_[(size_t)i] = std::cos(2.0f * kPi * (float)i / (float)n);
        sinT_[(size_t)i] = -std::sin(2.0f * kPi * (float)i / (float)n);
    }
    rev_.resize((size_t)n);
    int bits = 0; while ((1 << bits) < n) ++bits;
    for (int i = 0; i < n; ++i) {
        int r = 0;
        for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
        rev_[(size_t)i] = r;
    }
    peaks_.reserve(256);

    // ── the note dictionary: one column per candidate note -------------------
    // A note is a harmonic series (slightly stretched by string stiffness) with
    // a gently falling envelope, laid onto a semitone/3 log-frequency axis. The
    // observation (the spectral peaks laid on the same axis) is then explained
    // as a NON-NEGATIVE mix of notes, so a partial that two notes share is
    // explained once, not credited to both -- the fix for harmonic ghosts.
    nBins_ = (kTopMidi - kBaseMidi) * kBinsPerSemi + 3;
    note0_ = cfg_.midiLo;
    nNotes_ = std::max(1, cfg_.midiHi - cfg_.midiLo + 1);
    nAtoms_ = nNotes_ * kTimbres;
    const float fmax = std::min(6000.0f, 0.45f * cfg_.sampleRate);
    // Several TIMBRES per note. A fixed envelope was the root of the ghost notes: a bright pickup string
    // has loud 3rd/5th/9th partials the dictionary cannot explain, so the solver "explains" them with an
    // extra note sitting on them. Letting each note choose between dull / normal / bright / weak-fundamental
    // atoms means the bright partials belong to the real note, and a ghost is no longer the cheapest answer.
    static const float kEnv[kTimbres]  = {0.54f, 0.90f, 0.15f, 0.54f};
    static const float kFund[kTimbres] = {1.00f, 1.00f, 1.00f, 0.25f};
    std::vector<std::vector<float>> dense((size_t)nAtoms_, std::vector<float>((size_t)nBins_, 0.0f));
    cols_.assign((size_t)nAtoms_, Col());
    for (int j = 0; j < nNotes_; ++j) for (int tb = 0; tb < kTimbres; ++tb) {
        const int a = j * kTimbres + tb;
        const int midi = note0_ + j;
        const float f0 = 440.0f * std::pow(2.0f, (float)(midi - 69) / 12.0f);
        Col& col = cols_[(size_t)a];
        for (int h = 1; h <= kHarmonics; ++h) {
            const float fh = (float)h * f0 * std::sqrt(1.0f + cfg_.inharmonicity * (float)(h * h));
            if (fh > fmax) break;
            const float u = binCoord(fh);
            const int b0 = (int)std::floor(u);
            if (b0 < 0 || b0 + 1 >= nBins_) continue;
            const float fr = u - (float)b0;
            float w = std::pow((float)h, -kEnv[tb]);
            if (h == 1) w *= kFund[tb];
            if (col.n + 2 > kMaxTerms) break;
            col.bin[col.n] = b0;     col.w[col.n] = w * (1.0f - fr); ++col.n;
            col.bin[col.n] = b0 + 1; col.w[col.n] = w * fr;          ++col.n;
            dense[(size_t)a][(size_t)b0]     += w * (1.0f - fr);
            dense[(size_t)a][(size_t)b0 + 1] += w * fr;
        }
    }
    G_.assign((size_t)nAtoms_ * (size_t)nAtoms_, 0.0f);
    for (int a = 0; a < nAtoms_; ++a)
        for (int b = a; b < nAtoms_; ++b) {
            float s = 0;
            for (int k = 0; k < nBins_; ++k) s += dense[(size_t)a][(size_t)k] * dense[(size_t)b][(size_t)k];
            G_[(size_t)a * (size_t)nAtoms_ + (size_t)b] = G_[(size_t)b * (size_t)nAtoms_ + (size_t)a] = s;
        }
    y_.assign((size_t)nBins_, 0.0f);
    bvec_.assign((size_t)nAtoms_, 0.0f);
    x_.assign((size_t)nAtoms_, 0.0f);
    nx_.assign((size_t)nNotes_, 0.0f);
    grad_.assign((size_t)nAtoms_, 0.0f);
}

float PolyPitch::gate() const {
    return 0.02f * std::pow(10.0f, -2.0f * cfg_.sensitivity);   // 0.02 .. 0.0002
}

void PolyPitch::fft(float* re, float* im) const {
    const int n = cfg_.fftSize;
    for (int i = 0; i < n; ++i) {
        int j = rev_[(size_t)i];
        if (j > i) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
    }
    for (int len = 2; len <= n; len <<= 1) {
        const int half = len >> 1, step = n / len;
        for (int i = 0; i < n; i += len) {
            for (int k = 0; k < half; ++k) {
                const float wr = cosT_[(size_t)(k * step)], wi = sinT_[(size_t)(k * step)];
                const int a = i + k, b = a + half;
                const float tr = re[b] * wr - im[b] * wi;
                const float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr;        im[a] += ti;
            }
        }
    }
}

// Largest ORIGINAL peak amplitude within tolerance of f (0 if none).
float PolyPitch::peakAmpNear(float f) const {
    const float tol = std::max(0.021f * f, 2.4f);
    auto it = std::lower_bound(peaks_.begin(), peaks_.end(), f - tol,
                               [](const Peak& p, float v) { return p.freq < v; });
    float a = 0;
    for (; it != peaks_.end() && it->freq <= f + tol; ++it) a = std::max(a, it->amp);
    return a;
}

void PolyPitch::analyze(const float* x, std::vector<PolyNote>& out) {
    out.clear();
    const int F = cfg_.frame, N = cfg_.fftSize;
    const float fs = cfg_.sampleRate;

    double sum = 0;
    for (int i = 0; i < F; ++i) sum += x[i];
    const float dc = (float)(sum / F);
    double sq = 0;
    for (int i = 0; i < F; ++i) { const float v = x[i] - dc; sq += (double)v * v; }
    rms_ = (float)std::sqrt(sq / F);
    if (rms_ < gate()) return;

    for (int i = 0; i < F; ++i) { re_[(size_t)i] = (x[i] - dc) * win_[(size_t)i]; im_[(size_t)i] = 0.f; }
    for (int i = F; i < N; ++i) { re_[(size_t)i] = 0.f; im_[(size_t)i] = 0.f; }
    fft(re_.data(), im_.data());

    const float df = fs / (float)N;
    const int kHi = std::min(N / 2 - 2, (int)(std::min(6000.0f, 0.45f * fs) / df));
    const int kLo = std::max(2, (int)(55.0f / df));
    float maxMag = 0;
    for (int k = kLo - 1; k <= kHi + 1; ++k) {
        mag_[(size_t)k] = std::sqrt(re_[(size_t)k] * re_[(size_t)k] + im_[(size_t)k] * im_[(size_t)k]);
        if (k >= kLo && k <= kHi) maxMag = std::max(maxMag, mag_[(size_t)k]);
    }
    if (maxMag <= 0) return;

    // Tonality gate: a plucked string puts its strongest peak far above the
    // spectrum's floor; hiss does not. The floor is a LOW PERCENTILE (in a
    // dense chord spectrum the median sits on partial skirts).
    tmp_.assign(mag_.begin() + kLo, mag_.begin() + kHi + 1);
    std::nth_element(tmp_.begin(), tmp_.begin() + (std::ptrdiff_t)(tmp_.size() / 5), tmp_.end());
    const float floorMag = tmp_[tmp_.size() / 5] + 1e-12f;
    const float tonal = 14.0f - 6.0f * cfg_.sensitivity;           // peak/floor needed (sens 0.5 -> 11x)
    if (maxMag < tonal * floorMag) return;

    // ── 1. spectral peaks (parabolic-refined) ────────────────────────────
    const float dynDb = 36.0f + 22.0f * cfg_.sensitivity;
    const float thr = std::max(maxMag * std::pow(10.0f, -dynDb / 20.0f), 0.8f * tonal * floorMag);
    peaks_.clear();
    for (int k = kLo; k <= kHi; ++k) {
        const float b = mag_[(size_t)k];
        if (b <= thr || b < mag_[(size_t)k - 1] || b <= mag_[(size_t)k + 1]) continue;
        const float la = std::log(mag_[(size_t)k - 1] + 1e-12f), lb = std::log(b + 1e-12f), lc = std::log(mag_[(size_t)k + 1] + 1e-12f);
        const float den = la - 2.0f * lb + lc;
        float d = (den < -1e-9f) ? 0.5f * (la - lc) / den : 0.0f;
        d = std::max(-0.5f, std::min(0.5f, d));
        Peak p;
        p.freq = ((float)k + d) * df;
        p.amp  = 2.0f * std::exp(lb - 0.25f * (la - lc) * d) / winSum_;
        peaks_.push_back(p);
    }
    // drop side-lobes: a weak peak right next to a much stronger one
    {
        const float zone = 2.6f * fs / (float)F;
        for (size_t i = 0; i < peaks_.size(); ++i)
            for (size_t j = 0; j < peaks_.size(); ++j)
                if (i != j && peaks_[j].amp > peaks_[i].amp && std::fabs(peaks_[j].freq - peaks_[i].freq) < zone &&
                    peaks_[i].amp < 0.2f * peaks_[j].amp) { peaks_[i].amp = -peaks_[i].amp; break; }   // mark
        size_t w = 0;
        for (size_t i = 0; i < peaks_.size(); ++i) if (peaks_[i].amp > 0) peaks_[w++] = peaks_[i];
        peaks_.resize(w);
    }
    if (peaks_.empty()) return;

    // ── 2. the observation on the log-frequency axis (power-compressed) ──
    std::fill(y_.begin(), y_.end(), 0.0f);
    for (const Peak& p : peaks_) {
        const float u = binCoord(p.freq);
        const int b0 = (int)std::floor(u);
        if (b0 < 0 || b0 + 1 >= nBins_) continue;
        const float fr = u - (float)b0, a = std::pow(p.amp, 0.6f);
        y_[(size_t)b0] += a * (1.0f - fr);
        y_[(size_t)b0 + 1] += a * fr;
    }
    for (int j = 0; j < nAtoms_; ++j) {
        const Col& c = cols_[(size_t)j];
        float s = 0;
        for (int t = 0; t < c.n; ++t) s += c.w[t] * y_[(size_t)c.bin[t]];
        bvec_[(size_t)j] = s;
    }

    // ── 3. non-negative least squares by coordinate descent ──────────────
    std::fill(x_.begin(), x_.end(), 0.0f);
    grad_ = bvec_;                                            // gradient b - G x, kept up to date: an update costs one row, not a full dot product
    for (int sweep = 0; sweep < 40; ++sweep) {
        float change = 0;
        for (int j = 0; j < nAtoms_; ++j) {
            const float* g = &G_[(size_t)j * (size_t)nAtoms_];
            const float gjj = g[j];
            if (gjj <= 1e-9f) continue;
            const float nx = std::max(0.0f, x_[(size_t)j] + grad_[(size_t)j] / gjj);
            const float d = nx - x_[(size_t)j];
            if (d == 0.0f) continue;
            change += std::fabs(d);
            x_[(size_t)j] = nx;
            float* gr = grad_.data();
            for (int i = 0; i < nAtoms_; ++i) gr[i] -= g[i] * d;
        }
        if (change < 1e-4f) break;
    }
    // a note's weight = what all its timbre atoms carry together
    for (int j = 0; j < nNotes_; ++j) { float v = 0; for (int tb = 0; tb < kTimbres; ++tb) v += x_[(size_t)(j * kTimbres + tb)]; nx_[(size_t)j] = v; }

    // ── 4. one note per pitch class, strongest first ─────────────────────
    float xmax = 0;
    for (int j = 0; j < nNotes_; ++j) xmax = std::max(xmax, nx_[(size_t)j]);
    if (xmax <= 0) return;
    const float alpha = 0.16f - 0.10f * cfg_.sensitivity;           // sens 0.5 -> 0.11
    int bestOfPc[12]; float bestScore[12];
    for (int pc = 0; pc < 12; ++pc) { bestOfPc[pc] = -1; bestScore[pc] = 0; }
    for (int j = 0; j < nNotes_; ++j) {
        const int midi = note0_ + j;
        const float xv = nx_[(size_t)j];
        if (xv < alpha * xmax) continue;
        const float sc = xv * prior_[midi];
        const int pc = ((midi % 12) + 12) % 12;
        if (sc > bestScore[pc]) { bestScore[pc] = sc; bestOfPc[pc] = j; }
    }
    for (int pc = 0; pc < 12; ++pc) {
        if (bestOfPc[pc] < 0) continue;
        const int j = bestOfPc[pc], midi = note0_ + j;
        PolyNote n;
        n.midi = midi;
        n.strength = nx_[(size_t)j] / xmax;
        n.hz = 440.0f * std::pow(2.0f, (float)(midi - 69) / 12.0f);
        n.low = peakAmpNear(n.hz) + peakAmpNear(2.0f * n.hz);
        n.amp = n.low;
        out.push_back(n);
    }
    std::sort(out.begin(), out.end(), [](const PolyNote& a, const PolyNote& b) { return a.strength > b.strength; });

    // ── 5. harmonic ghosts (Klapuri-style "what does this note explain that nobody else does") ──
    // A weaker note whose partials are ALL partials of a stronger note (any octave of it, because the
    // solver may report the parent an octave off) is a ghost: a fifth/third/ninth ringing out of the
    // louder string. A real note brings partials of its own (its fundamental, odd partials ...).
    // Only candidates well below the parent are tested, so a quiet-but-real chord tone next to a
    // loud neighbour keeps its place unless it adds nothing new.
    static const bool noGhost = std::getenv("WR_NOGHOST") != nullptr;
    for (size_t i = 1; i < out.size() && !noGhost;) {
        const float fc = out[i].hz;
        float pa[8]; float amax = 0;
        for (int h = 1; h <= 8; ++h) { pa[h - 1] = peakAmpNear((float)h * fc * std::sqrt(1.0f + cfg_.inharmonicity * (float)(h * h))); amax = std::max(amax, pa[h - 1]); }
        int total = 0, unique = 0;
        bool weaker = false;
        for (int h = 1; h <= 8; ++h) {
            if (pa[h - 1] < 0.2f * amax || amax <= 0) continue;
            ++total;
            const float f = (float)h * fc;
            bool shared = false;
            for (size_t m = 0; m < i && !shared; ++m) {
                if (out[i].strength > 0.55f * out[m].strength) continue;
                weaker = true;
                for (int k = 0; k <= 2 && !shared; ++k) {
                    const float fp = out[m].hz / (float)(1 << k);
                    const float q = f / fp, hq = std::round(q);
                    if (hq >= 1.0f && hq <= 18.0f && std::fabs(q / hq - 1.0f) < 0.022f) shared = true;
                }
            }
            if (!shared) ++unique;
        }
        const bool ghost = weaker && total >= 2 && unique * 5 < total;           // under 20% of its partials are its own
        if (ghost) out.erase(out.begin() + (std::ptrdiff_t)i); else ++i;
    }
    if ((int)out.size() > cfg_.maxVoices) out.resize((size_t)cfg_.maxVoices);
}

// ── NoteTracker ──────────────────────────────────────────────────────────
void NoteTracker::reset() {
    for (auto& s : st_) s = State();
}

void NoteTracker::activeMidis(std::vector<int>& out) const {
    out.clear();
    for (const auto& s : st_) if ((s.on || s.pending) && s.lastMidi >= 0) out.push_back(s.lastMidi);
}

void NoteTracker::inject(int midi, float strength, std::vector<NoteEvent>& events) {
    if (midi < 0 || midi > 127) return;
    State& s = st_[midi % 12];
    if (s.on) return;
    s.on = true; s.pending = false; s.absent = 0; s.lock = p_.lockFrames; s.grace = 24;
    s.midi = s.lastMidi = midi; s.present = p_.onFrames; s.hist[0] = s.hist[1] = s.hist[2] = 0;
    events.push_back({midi, true, strength});
}

void NoteTracker::update(const std::vector<PolyNote>& det, bool silent, std::vector<NoteEvent>& events, bool allowNew) {
    for (int pc = 0; pc < 12; ++pc) {
        State& s = st_[pc];
        if (s.lock > 0) --s.lock;
        const PolyNote* d = nullptr;
        for (const auto& n : det) if (n.midi >= 0 && n.midi % 12 == pc) { d = &n; break; }
        const float strength = d ? d->strength : 0.0f;

        if (!s.on) {
            if (d && strength >= p_.onStrength && (allowNew || s.pending)) ++s.present; else { s.present = 0; s.pending = false; }
            if (s.present >= p_.onFrames) {
                if (!s.pending) {                    // seen long enough: now let the strength settle
                    s.pending = true; s.pendFrames = 0; s.maxStr = 0;
                    s.midi = d->midi;
                }
                ++s.pendFrames;
                s.maxStr = std::max(s.maxStr, strength);
                if (d) { s.lastMidi = d->midi; if (strength >= s.maxStr) s.midi = d->midi; }
                if (s.maxStr >= p_.confirmStrength || s.pendFrames >= p_.confirmFrames) {
                    s.on = true; s.pending = false; s.absent = 0; s.lock = p_.lockFrames;
                    if (d) { s.hist[0] = d->low; s.hist[1] = s.hist[2] = 0; }
                    events.push_back({s.midi, true, s.maxStr});
                }
            }
            continue;
        }
        // sounding
        if (d && strength >= p_.holdStrength) {
            s.absent = 0; s.grace = 0;
            if (d->midi == s.lastMidi) {
                float mn = 1e9f;
                for (float h : s.hist) if (h > 0) mn = std::min(mn, h);
                // A re-pluck makes the note's LOW partials jump; judging by those
                // only means a new neighbouring note, whose upper partials happen
                // to land on this one's, cannot fake a retrigger.
                if (s.lock == 0 && mn < 1e8f && d->low > p_.retrigger * mn) {
                    events.push_back({s.midi, false, 0.f});
                    events.push_back({s.midi, true, std::max(strength, 0.35f)});
                    s.lock = p_.lockFrames;
                    s.hist[0] = d->low; s.hist[1] = s.hist[2] = 0;       // restart the baseline at the new pluck
                } else {
                    s.hist[2] = s.hist[1]; s.hist[1] = s.hist[0]; s.hist[0] = d->low;
                }
            } else {
                s.hist[0] = d->low; s.hist[1] = s.hist[2] = 0;           // octave moved: amplitudes are not comparable
            }
            s.lastMidi = d->midi;
        } else {
            if (s.grace > 0 && !silent) { --s.grace; continue; }                 // announced by the fast path: give the spectral model time
            ++s.absent;
            if (s.absent >= (silent ? 1 : p_.offFrames)) {
                s.on = false; s.present = 0;
                events.push_back({s.midi, false, 0.f});
                s.hist[0] = s.hist[1] = s.hist[2] = 0;
            }
        }
    }
}


// -- YinFast ----------------------------------------------------------------
void YinFast::configure(float fs, int window, float minHz, float maxHz) {
    fs_ = fs; n_ = window;
    tauMin_ = std::max(2, (int)(fs / maxHz));
    tauMax_ = std::min(n_ / 2 + n_ / 4, (int)(fs / minHz));
    x_.assign((size_t)n_, 0.f); d_.assign((size_t)tauMax_ + 2, 0.f); cm_.assign((size_t)tauMax_ + 2, 1.f);
}

YinFast::Result YinFast::analyze(const float* in) {
    Result r;
    double sum = 0; for (int i = 0; i < n_; ++i) sum += in[i];
    const float dc = (float)(sum / n_);
    for (int i = 0; i < n_; ++i) x_[(size_t)i] = in[i] - dc;
    const int W = n_ - tauMax_;                         // integration window: the same samples for every lag
    if (W < 256) return r;
    const float* x = x_.data();
    for (int tau = 1; tau <= tauMax_; ++tau) {
        float s = 0;
        const float* a = x; const float* b = x + tau;
        for (int j = 0; j < W; ++j) { const float d = a[j] - b[j]; s += d * d; }
        d_[(size_t)tau] = s;
    }
    float run = 0; cm_[0] = 1.f;
    for (int tau = 1; tau <= tauMax_; ++tau) { run += d_[(size_t)tau]; cm_[(size_t)tau] = run > 1e-12f ? d_[(size_t)tau] * (float)tau / run : 1.f; }
    int best = 0;
    for (int tau = tauMin_; tau <= tauMax_ - 1; ++tau) {
        if (cm_[(size_t)tau] < 0.15f) {
            while (tau + 1 <= tauMax_ - 1 && cm_[(size_t)tau + 1] < cm_[(size_t)tau]) ++tau;
            best = tau; break;
        }
    }
    if (best == 0) return r;
    float bt = (float)best;
    if (best > tauMin_ && best < tauMax_ - 1) {
        const float s0 = cm_[(size_t)best - 1], s1 = cm_[(size_t)best], s2 = cm_[(size_t)best + 1];
        const float den = 2.0f * (2.0f * s1 - s0 - s2);
        if (std::fabs(den) > 1e-9f) bt += (s0 - s2) / den;
    }
    r.hz = fs_ / bt;
    const float m = 69.0f + 12.0f * std::log2(r.hz / 440.0f);
    r.midi = (int)std::lround(m);
    if (std::fabs(m - (float)r.midi) > 0.40f) return r;       // between two semitones: not a clean note
    r.clarity = 1.0f - cm_[(size_t)best];
    r.ok = true;
    return r;
}

// -- LivePoly ---------------------------------------------------------------
void LivePoly::configure(const PolyConfig& c) {
    pp_.configure(c);
    yin_.configure(c.sampleRate, std::getenv("WR_YINW") ? std::atoi(std::getenv("WR_YINW")) : 1152);
    tr_.reset();
    std::fill(std::begin(rmsHist_), std::end(rmsHist_), 0.f);
    yinPc_ = -1; yinStable_ = 0;
}

void LivePoly::process(const float* x, std::vector<NoteEvent>& events) {
    const int F = pp_.config().frame;
    tr_.activeMidis(act_); pp_.setPreferred(act_);
    pp_.analyze(x, det_);
    const float rms = pp_.lastRms();
    const bool sil = rms < pp_.gate();
    rmsHist_[rmsPos_] = rms; rmsPos_ = (rmsPos_ + 1) & 15;
    static const int   rampN = std::getenv("WR_RAMPN") ? std::atoi(std::getenv("WR_RAMPN")) : 4;
    static const float rampF = std::getenv("WR_RAMPF") ? (float)std::atof(std::getenv("WR_RAMPF")) : 1.5f;
    const float before = rmsHist_[(rmsPos_ + 16 - rampN) & 15];     // rampN analyses ago
    const bool ramping = useRamp && !sil && before > 0 && rms > rampF * before;

    if (useYin && !sil) {
        const YinFast::Result y = yin_.analyze(x + (F - yin_.window()));
        if (y.ok && y.clarity >= 0.85f && y.midi >= pp_.config().midiLo && y.midi <= pp_.config().midiHi) {
            const int pc = y.midi % 12;
            yinStable_ = (pc == yinPc_) ? yinStable_ + 1 : 1;
            yinPc_ = pc;
            if (yinStable_ >= 2) tr_.inject(y.midi, 0.6f, events);
        } else { yinPc_ = -1; yinStable_ = 0; }
    } else { yinPc_ = -1; yinStable_ = 0; }

    tr_.update(det_, sil, events, !ramping);
}

} // namespace wr
