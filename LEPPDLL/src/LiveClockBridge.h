// LiveClockBridge.h
// The one sample-rate / clock-domain converter of the engine (mono, float).
// Replaces LiveResampler (4-point Catmull-Rom, no anti-alias filter, allocated
// on the audio thread).
//
// What it does
//   * Converts a stream at srcHz to dstHz with a band-limited, Kaiser-windowed
//     sinc kernel (polyphase table, LINEAR interpolation between phases, so the
//     fractional position is exact -- no phase quantisation noise).
//   * Absorbs clock DRIFT between two devices (two crystals never run at exactly
//     the same speed) through setDriftTrim(): a tiny ratio nudge, never a jump.
//   * Three modes, picked automatically by configure():
//       BYPASS     src == dst and drift handling not engaged: a plain copy,
//                  zero delay, zero work.
//       FRACTIONAL src == dst but drift must be absorbed: short kernel, no
//                  band-limiting needed (ratio ~1.0001) -> lowest delay.
//       CONVERT    src != dst: full anti-alias / anti-image kernel.
//     In FRACTIONAL/CONVERT the delay is half the kernel length (linear phase),
//     reported by latencySamplesIn()/latencyMs().
//
// Real-time rules
//   configure() allocates and builds the tables -- call it from a NON-real-time
//   thread (stream start). process() never allocates, never locks, never throws.
//   The inner loop is an AVX2/FMA dot product: per 8 taps, one FMA builds the
//   phase-interpolated coefficients and one FMA accumulates.
#pragma once
#include <vector>
#include <cmath>
#include <cstring>
#include <cstddef>
#include <algorithm>
#if defined(__AVX2__)
  #include <immintrin.h>
#endif

class LiveClockBridge {
public:
    enum class Mode { Bypass, Fractional, Convert };

    // quality = zero-crossings per side of the kernel at the OUTPUT bandwidth.
    //   4..6  : lowest latency (fine for drift-only and gentle conversions)
    //   12    : balanced (default)
    //   24    : best stop-band, ~2x the delay
    // maxBlockIn = the largest block process() will ever be given.
    // allowBypass = when src == dst, start as a plain copy and only switch to the
    //   fractional filter when engageDrift() is called (different clocks).
    void configure(double srcHz, double dstHz, int quality, size_t maxBlockIn, bool allowBypass) {
        m_src = std::max(1.0, srcHz);
        m_dst = std::max(1.0, dstHz);
        m_nominalStep = m_src / m_dst;
        m_trim = 0.0;
        const bool equal = std::fabs(m_src - m_dst) < 0.5;

        if (equal) {
            m_mode = allowBypass ? Mode::Bypass : Mode::Fractional;
            // No rate change: the kernel only interpolates between samples, so a
            // short one is enough. Cutoff just under Nyquist.
            buildTable(std::clamp(quality / 2, 3, 12), 1.0, 0.92);
        } else {
            m_mode = Mode::Convert;
            // Down-conversion: cutoff follows the OUTPUT Nyquist (anti-alias).
            // Up-conversion: cutoff at the INPUT Nyquist (anti-image).
            const double scale = std::min(1.0, m_dst / m_src);
            buildTable(std::clamp(quality, 3, 64), scale, 0.94);
        }

        // history: the kernel window + the biggest block + slack
        m_hist.assign(maxBlockIn + (size_t)m_taps + 64, 0.0f);
        // Start "primed" with taps of silence so the very first output sample is
        // already at the right delay (no warm-up gap, no burst later).
        m_histLen = (size_t)m_taps;
        m_pos = (double)(m_taps / 2 - 1);
        if (m_mode == Mode::Bypass) m_pos = (double)m_histLen;   // a copy starts with the first real sample: zero delay
    }

    // Maximum number of output samples process() can produce for `nIn` input.
    size_t maxOut(size_t nIn) const {
        double step = m_nominalStep * (1.0 - kMaxTrim);
        return (size_t)std::ceil((double)nIn / step) + 4;
    }

    // Clock-drift correction: +trim consumes input FASTER (buffer downstream is
    // filling up -> make fewer output samples). Clamped to +-kMaxTrim.
    void setDriftTrim(double trim) { m_trim = std::clamp(trim, -kMaxTrim, kMaxTrim); }

    // Two different clocks at the same nominal rate: leave the copy path. The
    // switch is seamless: time keeps running, the filter just needs taps/2
    // future samples once, so this one call emits taps/2 fewer samples (the
    // downstream buffer absorbs it; there is no repeated or skipped sample).
    void engageDrift() { if (m_mode == Mode::Bypass) m_mode = Mode::Fractional; }

    Mode   mode() const { return m_mode; }
    int    taps() const { return m_taps; }
    // Files (not live): the first output is the FIRST input sample, exactly --
    // no built-in delay. Call right after configure(). Outputs then sit at input
    // times 0, step, 2 step... (the end needs taps of padding to come out).
    void alignToFirstSample() { if (m_mode != Mode::Bypass) m_pos = (double)m_histLen; }
    double latencySamplesIn() const { return m_mode == Mode::Bypass ? 0.0 : (double)m_taps / 2.0; }
    double latencyMs() const { return 1000.0 * latencySamplesIn() / m_src; }
    double ratio() const { return m_nominalStep * (1.0 + m_trim); }
    double trim() const { return m_trim; }

    // Convert `n` input samples; writes up to maxOut(n) samples to `out`.
    // Returns the number written. Real-time safe.
    size_t process(const float* in, size_t n, float* out) {
        if (m_mode == Mode::Bypass) {
            // Keep the history current so engaging later is seamless.
            appendHistory(in, n);
            std::memcpy(out, in, n * sizeof(float));
            m_pos = (double)m_histLen;   // next output instant = the next sample to arrive
            compact();
            return n;
        }

        appendHistory(in, n);
        const double step = m_nominalStep * (1.0 + m_trim);
        const int half = m_taps / 2;
        size_t produced = 0;
        for (;;) {
            const long ip = (long)m_pos;                      // floor (m_pos >= 0)
            const long first = ip - half + 1;
            if (first < 0) { m_pos += step; continue; }       // only after a reset
            if ((size_t)(first + m_taps) > m_histLen) break;  // needs future samples
            const double frac = m_pos - (double)ip;
            out[produced++] = dot(&m_hist[(size_t)first], frac);
            m_pos += step;
        }
        compact();
        return produced;
    }

    // ── Pull mode (the consumer asks for exactly n outputs) ─────────────────
    // inputNeededFor(n): how many MORE input samples must be fed before
    // generate(out, n) can produce all n. feed() appends them (it compacts
    // first, so at most maxBlockIn per call). generate() returns how many it
    // produced (< n only if it was fed too little = an underrun).
    size_t inputNeededFor(size_t n) const {
        if (n == 0) return 0;
        if (m_mode == Mode::Bypass) {
            const size_t have = m_histLen - (size_t)m_pos;
            return n > have ? n - have : 0;
        }
        const double step = m_nominalStep * (1.0 + m_trim);
        const double last = m_pos + (double)(n - 1) * step;
        const long needLen = (long)last - m_taps / 2 + 1 + m_taps;   // first + taps of the last output
        return needLen > (long)m_histLen ? (size_t)(needLen - (long)m_histLen) : 0;
    }
    void feed(const float* in, size_t n) { compact(); appendHistory(in, n); }
    size_t generate(float* out, size_t n) {
        size_t produced = 0;
        if (m_mode == Mode::Bypass) {
            size_t p = (size_t)m_pos;
            produced = std::min(n, m_histLen - p);
            std::memcpy(out, &m_hist[p], produced * sizeof(float));
            m_pos = (double)(p + produced);
            return produced;
        }
        const double step = m_nominalStep * (1.0 + m_trim);
        const int half = m_taps / 2;
        while (produced < n) {
            const long ip = (long)m_pos;
            const long first = ip - half + 1;
            if (first < 0) { m_pos += step; continue; }
            if ((size_t)(first + m_taps) > m_histLen) break;
            out[produced++] = dot(&m_hist[(size_t)first], m_pos - (double)ip);
            m_pos += step;
        }
        return produced;
    }

private:
    static constexpr double kMaxTrim = 0.01;    // +-10000 ppm hard ceiling (cheap onboard chips run 1500 ppm off: measured on a Realtek)
    static constexpr int    kPhases  = 512;

    void appendHistory(const float* in, size_t n) {
        if (m_histLen + n > m_hist.size()) n = m_hist.size() - m_histLen;   // never overflow (caller exceeded maxBlockIn)
        std::memcpy(&m_hist[m_histLen], in, n * sizeof(float));
        m_histLen += n;
    }

    // Drop the history no future output can reference (keeps taps of context).
    void compact() {
        const long keepFrom = (long)m_pos - m_taps / 2 + 1 - 1;
        if (keepFrom <= 0) return;
        const size_t k = std::min((size_t)keepFrom, m_histLen);
        std::memmove(&m_hist[0], &m_hist[k], (m_histLen - k) * sizeof(float));
        m_histLen -= k;
        m_pos -= (double)k;
    }

    static double besselI0(double x) {
        double sum = 1.0, term = 1.0, q = x * x / 4.0;
        for (int k = 1; k < 64; ++k) { term *= q / ((double)k * k); sum += term; if (term < 1e-12 * sum) break; }
        return sum;
    }

    // zeroCross = zero crossings per side at the cutoff bandwidth.
    // scale     = min(1, dst/src) for conversion, 1 for drift-only.
    // rolloff   = cutoff as a fraction of the (scaled) Nyquist.
    void buildTable(int zeroCross, double scale, double rolloff) {
        const double fc = scale * rolloff;                     // cutoff, in input-Nyquist units
        int halfW = (int)std::ceil((double)zeroCross / fc);    // half-width in input samples
        m_taps = ((2 * halfW + 7) / 8) * 8;                    // multiple of 8 for AVX
        const int half = m_taps / 2;
        const double beta = 8.6;                               // ~-90 dB side lobes
        const double i0b = besselI0(beta);
        const double pi = 3.14159265358979323846;

        // phase p in [0, kPhases]: fractional position f = p / kPhases.
        // tap j reads input index (ip - half + 1 + j); distance to the output
        // instant m_pos = ip + f is d = j - half + 1 - f.
        std::vector<double> tmp((size_t)(kPhases + 1) * m_taps);
        for (int p = 0; p <= kPhases; ++p) {
            const double f = (double)p / kPhases;
            double sum = 0.0;
            for (int j = 0; j < m_taps; ++j) {
                const double d = (double)(j - half + 1) - f;
                const double x = d / (double)half;             // window position in [-1, 1]
                double w = 0.0;
                if (std::fabs(x) < 1.0) w = besselI0(beta * std::sqrt(1.0 - x * x)) / i0b;
                const double a = pi * fc * d;
                const double s = (std::fabs(a) < 1e-12) ? 1.0 : std::sin(a) / a;
                const double h = fc * s * w;
                tmp[(size_t)p * m_taps + j] = h;
                sum += h;
            }
            // unity DC gain in every phase -> no ripple modulated by the drift
            if (std::fabs(sum) > 1e-12)
                for (int j = 0; j < m_taps; ++j) tmp[(size_t)p * m_taps + j] /= sum;
        }
        m_coef.assign((size_t)kPhases * m_taps, 0.0f);
        m_delta.assign((size_t)kPhases * m_taps, 0.0f);
        for (int p = 0; p < kPhases; ++p)
            for (int j = 0; j < m_taps; ++j) {
                const double a = tmp[(size_t)p * m_taps + j], b = tmp[(size_t)(p + 1) * m_taps + j];
                m_coef [(size_t)p * m_taps + j] = (float)a;
                m_delta[(size_t)p * m_taps + j] = (float)(b - a);
            }
    }

    float dot(const float* x, double frac) const {
        const double ph = frac * kPhases;
        int p = (int)ph;
        if (p >= kPhases) p = kPhases - 1;
        const float t = (float)(ph - p);
        const float* c = &m_coef [(size_t)p * m_taps];
        const float* d = &m_delta[(size_t)p * m_taps];
#if defined(__AVX2__)
        const __m256 tv = _mm256_set1_ps(t);
        __m256 acc0 = _mm256_setzero_ps(), acc1 = _mm256_setzero_ps();
        int j = 0;
        for (; j + 16 <= m_taps; j += 16) {
            __m256 k0 = _mm256_fmadd_ps(tv, _mm256_loadu_ps(d + j),     _mm256_loadu_ps(c + j));
            __m256 k1 = _mm256_fmadd_ps(tv, _mm256_loadu_ps(d + j + 8), _mm256_loadu_ps(c + j + 8));
            acc0 = _mm256_fmadd_ps(k0, _mm256_loadu_ps(x + j),     acc0);
            acc1 = _mm256_fmadd_ps(k1, _mm256_loadu_ps(x + j + 8), acc1);
        }
        for (; j < m_taps; j += 8) {
            __m256 k0 = _mm256_fmadd_ps(tv, _mm256_loadu_ps(d + j), _mm256_loadu_ps(c + j));
            acc0 = _mm256_fmadd_ps(k0, _mm256_loadu_ps(x + j), acc0);
        }
        __m256 acc = _mm256_add_ps(acc0, acc1);
        __m128 lo = _mm256_castps256_ps128(acc), hi = _mm256_extractf128_ps(acc, 1);
        __m128 s = _mm_add_ps(lo, hi);
        s = _mm_add_ps(s, _mm_movehl_ps(s, s));
        s = _mm_add_ss(s, _mm_shuffle_ps(s, s, 0x55));
        return _mm_cvtss_f32(s);
#else
        float acc = 0.f;
        for (int j = 0; j < m_taps; ++j) acc += (c[j] + t * d[j]) * x[j];
        return acc;
#endif
    }

    double m_src = 48000.0, m_dst = 48000.0, m_nominalStep = 1.0, m_trim = 0.0;
    Mode   m_mode = Mode::Bypass;
    int    m_taps = 8;
    std::vector<float> m_coef, m_delta;   // [kPhases][m_taps]
    std::vector<float> m_hist;
    size_t m_histLen = 0;
    double m_pos = 0.0;                   // output instant, in m_hist index units
};

// Keeps a downstream ring buffer at its target depth by nudging the bridge's
// ratio. The error is measured in SECONDS of buffered audio (so the loop
// behaves the same at every sample rate and buffer size), smoothed by a
// two-pole low-pass (removes the block sawtooth), and fed to a PI controller
// tuned as a critically-damped-ish 2nd-order loop: wn = 0.5 rad/s, zeta = 0.9
// -> settles in ~5-10 s, no oscillation. Output clamped to +-limitPpm (100 ppm
// = 0.17 cents, inaudible); the integrator stops while clamped (anti-windup).
// Big errors (start-up, gaps) are fixed by re-priming the bus, never here.
class DriftController {
public:
    void reset(double limitPpm = 500.0) { m_lim = limitPpm * 1e-6; m_smooth = m_smooth1 = -1.0; m_integ = 0.0; m_out = 0.0; }

    // depth/target in samples of the buffer's rate `rate`; dt = block duration (s).
    double update(double depth, double target, double dt, double rate) {
        if (m_smooth < 0.0) m_smooth = m_smooth1 = depth;
        const double a = 1.0 - std::exp(-dt / kSmoothSec);
        m_smooth1 += a * (depth - m_smooth1);      // two cascaded poles: the block sawtooth
        m_smooth  += a * (m_smooth1 - m_smooth);   // (and its slow beat) never reaches the ratio
        const double err = (m_smooth - target) / std::max(1.0, rate);   // seconds
        const double unclamped = kP * err + kI * (m_integ + err * dt);
        if (std::fabs(unclamped) < m_lim) m_integ += err * dt;           // anti-windup
        m_out = std::clamp(kP * err + kI * m_integ, -m_lim, m_lim);
        return m_out;
    }
    double smoothedDepth() const { return m_smooth; }
    double ppm() const { return m_out * 1e6; }

private:
    static constexpr double kSmoothSec = 0.30;
    static constexpr double kP = 0.9;    // 2*zeta*wn  (1 ms error -> 900 ppm before the clamp)
    static constexpr double kI = 0.25;   // wn^2
    double m_lim = 500e-6, m_smooth = -1.0, m_smooth1 = -1.0, m_integ = 0.0, m_out = 0.0;
};
