#include "CabinetEffect.h"
#include "LiveClockBridge.h"
#include "dr_wav.h"      // implementation lives in AudioAnalysis.cpp
#include <fftw3.h>
#include <immintrin.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>

namespace {

// IR -> engine rate (once, at load), with the converter's delay removed so the
// IR still starts at sample 0.
std::vector<float> resampleIR(const std::vector<float>& ir, double srcRate, double dstRate) {
    if (std::fabs(srcRate - dstRate) < 0.5) return ir;
    LiveClockBridge br;
    const size_t pad = 1024;
    br.configure(srcRate, dstRate, 24, ir.size() + pad + 64, /*allowBypass*/ false);
    std::vector<float> in(ir);
    in.resize(ir.size() + pad, 0.0f);                       // flush the filter tail
    std::vector<float> out(br.maxOut(in.size()));
    out.resize(br.process(in.data(), in.size(), out.data()));
    const size_t lat = (size_t)std::lround(br.latencySamplesIn() * dstRate / srcRate);
    if (lat >= out.size()) return {};
    return std::vector<float>(out.begin() + (long)lat, out.end());
}

} // namespace

CabinetEffect::CabinetEffect() = default;

CabinetEffect::~CabinetEffect() {
    if (m_planFwd) fftwf_destroy_plan((fftwf_plan)m_planFwd);
    if (m_planInv) fftwf_destroy_plan((fftwf_plan)m_planInv);
    if (m_fftIn)   fftwf_free(m_fftIn);
    if (m_fftOut)  fftwf_free(m_fftOut);
    if (m_ifftOut) fftwf_free(m_ifftOut);
}

bool CabinetEffect::init(const std::map<std::string, std::string>& params, int sampleRate) {
    auto get = [&](const char* k, const std::string& d) { auto it = params.find(k); return it != params.end() ? it->second : d; };
    m_sr = sampleRate > 0 ? sampleRate : 48000;
    auto num = [&](const char* k, double d) { try { return std::stod(get(k, std::to_string(d))); } catch (...) { return d; } };
    m_mix  = (float)std::clamp(num("mix", 1.0), 0.0, 1.0);
    m_gain = (float)std::pow(10.0, std::clamp(num("output_db", 0.0), -48.0, 24.0) / 20.0);
    const double maxMs = std::clamp(num("max_length_ms", 100.0), 5.0, 2000.0);

    const std::string path = get("ir_path", "");
    if (path.empty()) {
        std::cerr << "[cabinet] no ir_path set -- pick a cab IR .wav in the effect's params" << std::endl;
        return false;
    }
    unsigned int ch = 0, rate = 0;
    drwav_uint64 frames = 0;
    float* data = drwav_open_file_and_read_pcm_frames_f32(path.c_str(), &ch, &rate, &frames, nullptr);
    if (!data || frames == 0 || ch == 0) {
        std::cerr << "[cabinet] could not read IR '" << path << "'" << std::endl;
        if (data) drwav_free(data, nullptr);
        return false;
    }
    m_stereoIR = (ch >= 2);
    std::vector<float> irs[2];
    for (int c = 0; c < (m_stereoIR ? 2 : 1); ++c) {
        irs[c].resize((size_t)frames);
        for (drwav_uint64 i = 0; i < frames; ++i) irs[c][(size_t)i] = data[i * ch + (unsigned)c];
    }
    drwav_free(data, nullptr);

    // engine rate, length cap with a 5 ms fade-out, unit energy (loudness-safe)
    const size_t maxLen = (size_t)(maxMs * 0.001 * m_sr);
    double energy = 0.0;
    for (int c = 0; c < (m_stereoIR ? 2 : 1); ++c) {
        irs[c] = resampleIR(irs[c], (double)rate, m_sr);
        if (irs[c].size() > maxLen) {
            irs[c].resize(maxLen);
            const size_t fade = std::min(maxLen, (size_t)(0.005 * m_sr));
            for (size_t i = 0; i < fade; ++i)
                irs[c][maxLen - fade + i] *= 0.5f * (1.0f + std::cos(3.14159265f * (float)(i + 1) / (float)fade));
        }
        for (float v : irs[c]) energy += (double)v * v;
    }
    if (energy <= 0.0) { std::cerr << "[cabinet] IR is silent" << std::endl; return false; }
    const float norm = (float)(1.0 / std::sqrt(energy / (m_stereoIR ? 2.0 : 1.0)));
    for (int c = 0; c < (m_stereoIR ? 2 : 1); ++c) for (float& v : irs[c]) v *= norm;

    // FFT plans (non-real-time; FFTW_ESTIMATE never touches the buffers)
    m_fftIn   = fftwf_alloc_real(2 * kP);
    m_ifftOut = fftwf_alloc_real(2 * kP);
    m_fftOut  = fftwf_alloc_complex(kP + 1);
    m_planFwd = fftwf_plan_dft_r2c_1d(2 * kP, m_fftIn, (fftwf_complex*)m_fftOut, FFTW_ESTIMATE);
    m_planInv = fftwf_plan_dft_c2r_1d(2 * kP, (fftwf_complex*)m_fftOut, m_ifftOut, FFTW_ESTIMATE);
    if (!m_planFwd || !m_planInv) return false;

    for (int c = 0; c < (m_stereoIR ? 2 : 1); ++c)
        m_conv[c].build(irs[c], m_planFwd, m_planInv, m_fftIn, m_fftOut, m_ifftOut);
    if (!m_stereoIR) m_conv[1].build(irs[0], m_planFwd, m_planInv, m_fftIn, m_fftOut, m_ifftOut);

    std::cout << "[cabinet] '" << path << "' " << ch << "ch @" << rate << " Hz -> " << irs[0].size() << " taps @"
              << (int)m_sr << " Hz (" << (1000.0 * irs[0].size() / m_sr) << " ms), zero latency" << std::endl;
    return true;
}

void CabinetEffect::Convolver::build(const std::vector<float>& ir, void* planFwd, void*, float* fftIn, void* fftOut, float*) {
    head.assign(kP, 0.0f);
    for (int j = 0; j < kP; ++j) head[j] = (size_t)(kP - 1 - j) < ir.size() ? ir[(size_t)(kP - 1 - j)] : 0.0f;   // reversed
    hist.assign(2 * kP, 0.0f);
    histPos = 0;

    const size_t tailLen = ir.size() > (size_t)kP ? ir.size() - kP : 0;
    K = (int)((tailLen + kP - 1) / kP);
    const int B = kP + 1;
    Hre.assign((size_t)K * B, 0.0f); Him.assign((size_t)K * B, 0.0f);
    Xre.assign((size_t)K * B, 0.0f); Xim.assign((size_t)K * B, 0.0f);
    fftwf_complex* F = (fftwf_complex*)fftOut;
    for (int k = 0; k < K; ++k) {
        std::fill(fftIn, fftIn + 2 * kP, 0.0f);
        for (int i = 0; i < kP; ++i) {
            const size_t idx = (size_t)kP + (size_t)k * kP + (size_t)i;
            if (idx < ir.size()) fftIn[i] = ir[idx];
        }
        fftwf_execute_dft_r2c((fftwf_plan)planFwd, fftIn, F);
        for (int b = 0; b < B; ++b) { Hre[(size_t)k * B + b] = F[b][0]; Him[(size_t)k * B + b] = F[b][1]; }
    }
    fdlPos = 0;
    olsIn.assign(2 * kP, 0.0f);
    tailOut.assign(kP, 0.0f);
    blockPos = 0;
}

void CabinetEffect::Convolver::clear() {
    std::fill(hist.begin(), hist.end(), 0.0f);
    std::fill(Xre.begin(), Xre.end(), 0.0f); std::fill(Xim.begin(), Xim.end(), 0.0f);
    std::fill(olsIn.begin(), olsIn.end(), 0.0f);
    std::fill(tailOut.begin(), tailOut.end(), 0.0f);
    histPos = 0; fdlPos = 0; blockPos = 0;
}

float CabinetEffect::Convolver::processSample(float x, void* planFwd, void* planInv, float* fftIn, void* fftOut, float* ifftOut) {
    // head: direct FIR over the last kP inputs (newest included) -> zero latency
    histPos = (histPos + 1) % kP;
    hist[(size_t)histPos] = x;
    hist[(size_t)histPos + kP] = x;
    const float* w = &hist[(size_t)histPos + 1];   // oldest .. newest
#if defined(__AVX2__)
    __m256 acc = _mm256_setzero_ps();
    for (int j = 0; j < kP; j += 8) acc = _mm256_fmadd_ps(_mm256_loadu_ps(w + j), _mm256_loadu_ps(&head[(size_t)j]), acc);
    __m128 s = _mm_add_ps(_mm256_castps256_ps128(acc), _mm256_extractf128_ps(acc, 1));
    s = _mm_add_ps(s, _mm_movehl_ps(s, s));
    s = _mm_add_ss(s, _mm_shuffle_ps(s, s, 0x55));
    float y = _mm_cvtss_f32(s);
#else
    float y = 0.0f;
    for (int j = 0; j < kP; ++j) y += w[j] * head[(size_t)j];
#endif

    if (K == 0) return y;
    y += tailOut[(size_t)blockPos];
    olsIn[(size_t)kP + blockPos] = x;
    if (++blockPos == kP) {
        // block complete: its tail contribution is due from the NEXT sample on
        blockPos = 0;
        const int B = kP + 1;
        fftwf_complex* F = (fftwf_complex*)fftOut;
        std::memcpy(fftIn, olsIn.data(), sizeof(float) * 2 * kP);
        fftwf_execute_dft_r2c((fftwf_plan)planFwd, fftIn, F);
        float* xr = &Xre[(size_t)fdlPos * B];
        float* xi = &Xim[(size_t)fdlPos * B];
        for (int b = 0; b < B; ++b) { xr[b] = F[b][0]; xi[b] = F[b][1]; }
        // Y = sum_k X(block - k) * H_k   (split complex, vectorisable)
        static thread_local float yr[kP + 1], yi[kP + 1];
        std::fill(yr, yr + B, 0.0f); std::fill(yi, yi + B, 0.0f);
        for (int k = 0; k < K; ++k) {
            const int slot = (fdlPos - k + K) % K;
            const float* ar = &Xre[(size_t)slot * B]; const float* ai = &Xim[(size_t)slot * B];
            const float* hr = &Hre[(size_t)k * B];    const float* hi = &Him[(size_t)k * B];
            for (int b = 0; b < B; ++b) {
                yr[b] += ar[b] * hr[b] - ai[b] * hi[b];
                yi[b] += ar[b] * hi[b] + ai[b] * hr[b];
            }
        }
        fdlPos = (fdlPos + 1) % K;
        for (int b = 0; b < B; ++b) { F[b][0] = yr[b]; F[b][1] = yi[b]; }
        fftwf_execute_dft_c2r((fftwf_plan)planInv, F, ifftOut);
        const float inv = 1.0f / (float)(2 * kP);
        for (int i = 0; i < kP; ++i) tailOut[(size_t)i] = ifftOut[kP + i] * inv;   // overlap-save: keep the 2nd half
        std::memcpy(olsIn.data(), olsIn.data() + kP, sizeof(float) * kP);
    }
    return y;
}

void CabinetEffect::process(float* buf, size_t n) {
    if (!m_planFwd) return;
    const float wet = m_mix * m_gain, dry = (1.0f - m_mix) * m_gain;
    // Mono-in-stereo (what the amp outputs) with a mono IR: convolve once.
    bool mono = !m_stereoIR;
    if (mono) for (size_t i = 0; i < n; ++i) if (buf[2 * i] != buf[2 * i + 1]) { mono = false; break; }
    // mono -> stereo: the right convolver was idle; give it the left one's state
    // once (same sizes: element copy, no allocation) so it starts in step.
    if (!m_stereoIR && !mono && m_wasMono) m_conv[1] = m_conv[0];
    m_wasMono = mono;
    for (size_t i = 0; i < n; ++i) {
        const float L = buf[2 * i], R = buf[2 * i + 1];
        const float yl = m_conv[0].processSample(L, m_planFwd, m_planInv, m_fftIn, m_fftOut, m_ifftOut);
        const float yr = mono ? yl : m_conv[1].processSample(R, m_planFwd, m_planInv, m_fftIn, m_fftOut, m_ifftOut);
        buf[2 * i]     = dry * L + wet * yl;
        buf[2 * i + 1] = dry * R + wet * yr;
    }
}

void CabinetEffect::reset() { m_conv[0].clear(); m_conv[1].clear(); }
