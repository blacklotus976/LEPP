// RateConv.h -- the amp's sample-rate converter around a pedal, or around a run of neighbouring pedals at the same rate.
// A pedal never converts its own rate (LeppPedal.h): it says what it needs, the rate unit decides, and the amp converts here.
//
//   up by L (a whole number):   in front of the pedal(s) L times the rate, back down after. L a power of two: the minimum-phase
//                               half-band IIR cascade the pedals used inside before (aa::OversamplerN: ~100 dB, almost no delay),
//                               so their sound is unchanged. Any other L (3, 5, 6 ...): a polyphase windowed-sinc FIR (Kaiser).
//   down by M (a whole number): the pedal(s) run at 1/M of the rate (cheaper, darker). The same FIR family; the low-rate side
//                               gets a varying number of samples per block, so the way back goes through a small FIFO (M samples
//                               of delay).
// Everything is allocated in the constructor (never on the audio thread); reset() only clears.
#pragma once
#include "../AntiAlias.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace ratec {

// The FIR prototype: a windowed sinc at the HIGH rate, cutoff 0.45 of the LOW rate (so the band edge sits under the low Nyquist),
// Kaiser beta 9 (about 90 dB), K taps per phase.
inline std::vector<float> designSinc(int R, int K) {
    const int N = R * K; std::vector<float> h((size_t)N);
    const double fc = 0.45 / R, beta = 9.0, mid = (N - 1) * 0.5;
    const auto i0 = [](double x) { double s = 1, t = 1; for (int k = 1; k < 30; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; } return s; };
    double sum = 0;
    for (int n = 0; n < N; ++n) {
        const double t = n - mid, sinc = t == 0 ? 2 * fc : std::sin(2 * 3.141592653589793 * fc * t) / (3.141592653589793 * t);
        const double w = i0(beta * std::sqrt(std::max(0.0, 1.0 - (t / mid) * (t / mid)))) / i0(beta);
        h[(size_t)n] = (float)(sinc * w); sum += sinc * w;
    }
    for (float& v : h) v = (float)(v / sum);   // unity gain at DC
    return h;
}

// One channel: up by R (one low sample in, R high samples out) and down by R (R high samples in, one low sample out).
struct PolyChan {
    int R = 1, K = 16; const std::vector<float>* h = nullptr;
    std::vector<float> lo, hi; int lp = 0, hp = 0;   // rings: the last K low samples, the last R*K high samples
    void init(int r, int k, const std::vector<float>* proto) { R = r; K = k; h = proto; lo.assign((size_t)K, 0.0f); hi.assign((size_t)(R * K), 0.0f); reset(); }
    void reset() { std::fill(lo.begin(), lo.end(), 0.0f); std::fill(hi.begin(), hi.end(), 0.0f); lp = hp = 0; }
    inline void up(float x, float* out) {   // R outputs
        lp = (lp + 1) % K; lo[(size_t)lp] = x;
        for (int p = 0; p < R; ++p) {
            float s = 0; int at = lp;
            for (int t = 0; t < K; ++t) { s += (*h)[(size_t)(t * R + p)] * lo[(size_t)at]; at = at == 0 ? K - 1 : at - 1; }
            out[p] = s * (float)R;
        }
    }
    inline void push(float x) { hp = (hp + 1) % (R * K); hi[(size_t)hp] = x; }   // a high sample in
    inline float down() const {   // the filtered value at the newest high sample
        float s = 0; int at = hp; const int N = R * K;
        for (int j = 0; j < N; ++j) { s += (*h)[(size_t)j] * hi[(size_t)at]; at = at == 0 ? N - 1 : at - 1; }
        return s;
    }
};

struct RateConv {
    int L = 1, M = 1;                  // up by L, or down by M (one of them is 1)
    bool pow2 = false;
    aa::OversamplerN osUp[2], osDn[2];
    std::vector<float> proto; PolyChan cu[2], cd[2];
    std::vector<float> fifo; size_t fr = 0, fw = 0, fn = 0; int dPhase = 0;   // the way back from a lower rate
    RateConv(int up, int down) : L(std::max(1, up)), M(std::max(1, down)) {
        if (M > 1) L = 1;
        pow2 = L > 1 && (L & (L - 1)) == 0 && L <= 16;
        if (pow2) for (int c = 0; c < 2; ++c) { osUp[c].init(L, 100.0, true); osDn[c].init(L, 100.0, true); }
        else {
            const int R = L > 1 ? L : M;
            if (R > 1) { proto = designSinc(R, 16); for (int c = 0; c < 2; ++c) { cu[c].init(R, 16, &proto); cd[c].init(R, 16, &proto); } }
        }
        fifo.assign((size_t)(2 * (8192 + 64)), 0.0f);
        reset();
    }
    int ratioUp() const { return L; }
    int ratioDown() const { return M; }
    void reset() {
        for (int c = 0; c < 2; ++c) { osUp[c].reset(); osDn[c].reset(); cu[c].reset(); cd[c].reset(); }
        std::fill(fifo.begin(), fifo.end(), 0.0f); fr = fw = 0; dPhase = 0;
        fn = 0; if (M > 1) for (int k = 0; k < M; ++k) fifoPush(0.0f, 0.0f);   // M samples of delay on the way back
    }
    // ---- up by L: n frames in (stereo, interleaved) -> n*L frames out
    void upBlock(const float* in, size_t n, float* out) {
        float t[2][16];
        for (size_t i = 0; i < n; ++i) {
            for (int c = 0; c < 2; ++c) { if (pow2) osUp[c].upBlock(in[2 * i + c], t[c]); else cu[c].up(in[2 * i + c], t[c]); }
            for (int k = 0; k < L; ++k) { out[2 * (i * L + k)] = t[0][k]; out[2 * (i * L + k) + 1] = t[1][k]; }
        }
    }
    void downBlock(const float* in, size_t n, float* out) {   // n*L frames in -> n frames out
        float t[16];
        for (size_t i = 0; i < n; ++i)
            for (int c = 0; c < 2; ++c) {
                if (pow2) { for (int k = 0; k < L; ++k) t[k] = in[2 * (i * L + k) + c]; out[2 * i + c] = osDn[c].downBlock(t); }
                else { for (int k = 0; k < L; ++k) cd[c].push(in[2 * (i * L + k) + c]); out[2 * i + c] = cd[c].down(); }
            }
    }
    // ---- down by M: n frames in -> however many low frames are due (returned)
    size_t decimate(const float* in, size_t n, float* lowOut) {
        size_t k = 0;
        for (size_t i = 0; i < n; ++i) {
            cd[0].push(in[2 * i]); cd[1].push(in[2 * i + 1]);
            if (++dPhase >= M) { dPhase = 0; lowOut[2 * k] = cd[0].down(); lowOut[2 * k + 1] = cd[1].down(); ++k; }
        }
        return k;
    }
    void interpolate(const float* low, size_t k, float* out, size_t n) {   // k low frames in, n frames out (through the FIFO)
        float t[2][16];
        for (size_t i = 0; i < k; ++i) { cu[0].up(low[2 * i], t[0]); cu[1].up(low[2 * i + 1], t[1]); for (int q = 0; q < M; ++q) fifoPush(t[0][q], t[1][q]); }
        for (size_t i = 0; i < n; ++i) { if (fn == 0) { out[2 * i] = out[2 * i + 1] = 0.0f; continue; } out[2 * i] = fifo[2 * fr]; out[2 * i + 1] = fifo[2 * fr + 1]; fr = (fr + 1) % (fifo.size() / 2); --fn; }
    }
private:
    void fifoPush(float a, float b) { const size_t cap = fifo.size() / 2; if (fn >= cap) return; fifo[2 * fw] = a; fifo[2 * fw + 1] = b; fw = (fw + 1) % cap; ++fn; }
};

} // namespace ratec
