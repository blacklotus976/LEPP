// AmpPlate.h -- the figure-of-eight plate reverb of Jon Dattorro, "Effect Design, Part 1: Reverberator and Other Filters", JAES 45(9), 1997.
// Input: a one-pole bandwidth filter and four Schroeder all-pass diffusers (142, 107, 379, 277 samples at 29 761 Hz; coefficients 0.75, 0.75, 0.625, 0.625).
// Tank: two halves, each [a slowly modulated all-pass (672 / 908 samples, -0.7)] -> [delay (4453 / 4217)] -> [damping one-pole] x DECAY -> [all-pass (1800 / 2656, 0.5)]
// -> [delay (3720 / 3163)], the end of each half feeding the start of the other. Output: seven taps from the delay lines and all-passes of both halves
// (3 of them from one side, 4 from the other, alternating signs), for left and right. All delay lengths scale with the sample rate / 29 761.
// DECAY is the reverberation time: the gain of one half-loop is 10^(-3 T_half / RT60), T_half the delay of one half.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

struct DattorroPlate {
    struct Line {   // a delay line with taps by age; optionally a Schroeder all-pass (y = -g x + z, z = x + g y delayed)
        std::vector<float> b; int w = 0, n = 1;
        void init(int len) { n = std::max(2, len); b.assign((size_t)n + 2, 0.0f); w = 0; }
        void clear() { std::fill(b.begin(), b.end(), 0.0f); w = 0; }
        inline float tap(int age) const { int i = w - 1 - age; if (i < 0) i += (int)b.size(); return b[(size_t)i]; }   // age < size: one wrap at most   // age 0 = the newest
        inline float tapF(float age) const { const int a = (int)age; const float f = age - (float)a; return tap(a) * (1.0f - f) + tap(a + 1) * f; }
        inline void push(float x) { b[(size_t)w] = x; if (++w >= (int)b.size()) w = 0; }
        inline float apf(float x, float g) { const float d = tap(n - 1); const float v = x - g * d; push(v); return d + g * v; }       // the all-pass of the paper
        inline float apfMod(float x, float g, float delay) { const float d = tapF(delay - 1.0f); const float v = x - g * d; push(v); return d + g * v; }
    };
    Line in[4], aM[2], d1[2], a2[2], d2[2];
    double sr = 48000, scale = 1.0; float bw = 0.9995f, damp = 0.3f, decay = 0.7f, dd1 = 0.7f, dd2 = 0.5f;
    float lpIn = 0, lp[2] = { 0, 0 }, endv[2] = { 0, 0 }; float lfoPh = 0, lfoInc = 0, modDepth = 8.0f; int mLen[2] = { 672, 908 };
    int tapsL[7], tapsR[7];
    void init(double s) {
        sr = s; scale = s / 29761.0; auto L = [&](int k) { return (int)std::lround(k * scale); };
        static const int di[4] = { 142, 107, 379, 277 }; for (int i = 0; i < 4; ++i) in[i].init(L(di[i]));
        const int m[2] = { 672, 908 }, x1[2] = { 4453, 4217 }, y2[2] = { 1800, 2656 }, x2[2] = { 3720, 3163 };
        for (int h = 0; h < 2; ++h) { mLen[h] = L(m[h]); aM[h].init(L(m[h]) + (int)std::ceil(modDepth * scale) + 4); d1[h].init(L(x1[h])); a2[h].init(L(y2[h])); d2[h].init(L(x2[h])); }
        lfoInc = (float)(2.0 * 3.14159265358979 * 1.0 / s);
        static const int tl[7] = { 266, 2974, 1913, 1996, 1990, 187, 1066 }, tr[7] = { 353, 3627, 1228, 2673, 2111, 335, 121 };   // the output taps, in samples at 29 761 Hz: scaled once here
        for (int i = 0; i < 7; ++i) { tapsL[i] = L(tl[i]); tapsR[i] = L(tr[i]); }
        reset();
    }
    void reset() { for (auto& l : in) l.clear(); for (int h = 0; h < 2; ++h) { aM[h].clear(); d1[h].clear(); a2[h].clear(); d2[h].clear(); lp[h] = endv[h] = 0; } lpIn = 0; lfoPh = 0; }
    // RT60 in seconds; tone 0..1 (0 dark .. 1 bright)
    void set(float rt60, float tone) {
        const double half = (672 + 4453 + 1800 + 3720) / 29761.0;   // seconds of one half-loop (the second half is about the same)
        decay = (float)std::clamp(std::pow(10.0, -3.0 * half / std::max(0.2, (double)rt60)), 0.0, 0.9995);
        damp = std::clamp(0.45f * (1.0f - tone) + 0.02f, 0.0f, 0.9f); damp = (float)std::pow((double)damp, 29761.0 / sr);   // the same darkness at any rate
        bw = 0.9995f; dd1 = 0.7f; dd2 = std::clamp(decay + 0.15f, 0.25f, 0.5f);   // the paper: decay diffusion 2 = decay + 0.15, between 0.25 and 0.5
    }
    // one mono sample in, a stereo pair out
    inline void process(float x, float& outL, float& outR) {
        lpIn += bw * (x - lpIn) * 1.0f; float v = lpIn;
        { static const float g[4] = { 0.75f, 0.75f, 0.625f, 0.625f }; for (int i = 0; i < 4; ++i) v = in[i].apf(v, g[i]); }
        lfoPh += lfoInc; if (lfoPh > 6.2831853f) lfoPh -= 6.2831853f;
        const float md = (float)(modDepth * scale), mod0 = md * std::cos(lfoPh), mod1 = md * std::sin(lfoPh);
        float e[2];
        for (int h = 0; h < 2; ++h) {
            float t = v + decay * endv[1 - h];
            t = aM[h].apfMod(t, -dd1, (float)mLen[h] + (h ? mod1 : mod0));
            { const float o = d1[h].tap(d1[h].n - 1); d1[h].push(t); t = o; }
            lp[h] += (1.0f - damp) * (t - lp[h]); t = lp[h];   // (the decay is applied once per half, where the other half feeds in)
            t = a2[h].apf(t, dd2);
            { const float o = d2[h].tap(d2[h].n - 1); d2[h].push(t); e[h] = o; }
        }
        endv[0] = e[0]; endv[1] = e[1];
        // the taps of the paper's table (outputs of the right half for the left channel, and the other way round), scaled in init
        const int* tL = tapsL; const int* tR = tapsR;
        const float L = d1[1].tap(tL[0]) + d1[1].tap(tL[1]) - a2[1].tap(tL[2]) + d2[1].tap(tL[3]) - d1[0].tap(tL[4]) - a2[0].tap(tL[5]) - d2[0].tap(tL[6]);
        const float R = d1[0].tap(tR[0]) + d1[0].tap(tR[1]) - a2[0].tap(tR[2]) + d2[0].tap(tR[3]) - d1[1].tap(tR[4]) - a2[1].tap(tR[5]) - d2[1].tap(tR[6]);
        outL = 0.6f * L; outR = 0.6f * R;
    }
};
