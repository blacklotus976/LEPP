#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "CabinetEffect.h"
#include "LiveClockBridge.h"
#include "dr_wav.h"      // implementation lives in AudioAnalysis.cpp
#include <fftw3.h>
#include <windows.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <immintrin.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>

// FFTW plans (made once) + one scratch set per thread that may run them:
// `rt*` for the audio thread, `bld*` for building a kernel on the UI thread.
// fftwf_execute_dft_* with explicit arrays is thread-safe; planning is not,
// which is why planning happens only in the constructor.
struct CabinetEffect::Fft {
    fftwf_plan fwd = nullptr, inv = nullptr;
    float* rtIn = nullptr;  fftwf_complex* rtSpec = nullptr;  float* rtOut = nullptr;
    float* bldIn = nullptr; fftwf_complex* bldSpec = nullptr;
    Fft() {
        rtIn  = fftwf_alloc_real(2 * kP); rtOut = fftwf_alloc_real(2 * kP); rtSpec = fftwf_alloc_complex(kP + 1);
        bldIn = fftwf_alloc_real(2 * kP); bldSpec = fftwf_alloc_complex(kP + 1);
        fwd = fftwf_plan_dft_r2c_1d(2 * kP, rtIn, rtSpec, FFTW_ESTIMATE);
        inv = fftwf_plan_dft_c2r_1d(2 * kP, rtSpec, rtOut, FFTW_ESTIMATE);
    }
    ~Fft() {
        if (fwd) fftwf_destroy_plan(fwd);
        if (inv) fftwf_destroy_plan(inv);
        fftwf_free(rtIn); fftwf_free(rtOut); fftwf_free(rtSpec); fftwf_free(bldIn); fftwf_free(bldSpec);
    }
};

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

std::string rememberFile() {
    char appdata[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, appdata))) return {};
    std::string dir = std::string(appdata) + "\\LEPP";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\cabinet_ir.txt";
}

std::string pickWavFile() {
    std::string result;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dlg = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))) && dlg) {
        COMDLG_FILTERSPEC types[] = { { L"Impulse response (*.wav)", L"*.wav" }, { L"All files", L"*.*" } };
        dlg->SetFileTypes(2, types);
        dlg->SetTitle(L"Cabinet: choose an impulse response (.wav)");
        if (SUCCEEDED(dlg->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR w = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &w)) && w) {
                    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
                    if (len > 1) { result.assign(len - 1, '\0'); WideCharToMultiByte(CP_UTF8, 0, w, -1, &result[0], len, nullptr, nullptr); }
                    CoTaskMemFree(w);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return result;
}

} // namespace

CabinetEffect::CabinetEffect() : m_fft(std::make_unique<Fft>()) {}

CabinetEffect::~CabinetEffect() {
    if (m_picker.joinable()) {
        // Close a picker that is still open (its windows belong to its thread).
        while (m_picking.load()) {
            if (const DWORD tid = m_pickerTid.load())
                EnumThreadWindows(tid,[](HWND w, LPARAM) -> BOOL { PostMessageW(w, WM_CLOSE, 0, 0); return TRUE; }, 0);
            Sleep(20);
        }
        m_picker.join();
    }
    delete m_live.exchange(nullptr);
    delete m_next.exchange(nullptr);
    delete m_trash.exchange(nullptr);
}

bool CabinetEffect::init(const std::map<std::string, std::string>& params, int sampleRate) {
    auto get = [&](const char* k, const std::string& d) { auto it = params.find(k); return it != params.end() ? it->second : d; };
    auto num = [&](const char* k, double d) { try { return std::stod(get(k, std::to_string(d))); } catch (...) { return d; } };
    m_sr    = sampleRate > 0 ? sampleRate : 48000;
    m_mix   = (float)std::clamp(num("mix", 1.0), 0.0, 1.0);
    m_gain  = (float)std::pow(10.0, std::clamp(num("output_db", 0.0), -48.0, 24.0) / 20.0);
    m_maxMs = std::clamp(num("max_length_ms", 100.0), 5.0, 2000.0);
    if (!m_fft->fwd || !m_fft->inv) return false;

    std::string path = get("ir_path", "");
    if (path == "none") return true;                      // a host that manages its own IRs (the amp's IR slots): start empty
    if (path.empty()) {                                   // the IR picked last time
        std::ifstream f(rememberFile());
        std::getline(f, path);
    }
    if (path.empty()) {
        std::cout << "[cabinet] no IR yet: passing audio through -- press the effect's UI button to pick a cab IR .wav" << std::endl;
        return true;
    }
    if (!loadIR(path)) std::cout << "[cabinet] passing audio through until a valid IR is picked" << std::endl;
    return true;   // never reject the stage: without an IR it is a clean pass-through
}

bool CabinetEffect::createScreen() {
    if (m_picking.exchange(true)) return false;          // one picker at a time
    if (m_picker.joinable()) m_picker.join();            // the previous one has finished
    m_picker = std::thread([this] {
        m_pickerTid.store(GetCurrentThreadId());
        const std::string path = pickWavFile();
        if (!path.empty() && loadIR(path)) {
            std::ofstream f(rememberFile(), std::ios::trunc);
            f << path << "\n";
        }
        m_picking.store(false);
    });
    return false;   // the picker is the whole "screen"
}

bool CabinetEffect::loadIR(const std::string& path) {
    unsigned int ch = 0, rate = 0;
    drwav_uint64 frames = 0;
    float* data = drwav_open_file_and_read_pcm_frames_f32(path.c_str(), &ch, &rate, &frames, nullptr);
    if (!data || frames == 0 || ch == 0) {
        std::cerr << "[cabinet] could not read IR '" << path << "'" << std::endl;
        if (data) drwav_free(data, nullptr);
        return false;
    }
    const bool stereo = (ch >= 2);
    std::vector<float> irs[2];
    for (int c = 0; c < (stereo ? 2 : 1); ++c) {
        irs[c].resize((size_t)frames);
        for (drwav_uint64 i = 0; i < frames; ++i) irs[c][(size_t)i] = data[i * ch + (unsigned)c];
    }
    drwav_free(data, nullptr);

    // engine rate, length cap with a 5 ms fade-out, unit energy (loudness-safe)
    const size_t maxLen = (size_t)(m_maxMs * 0.001 * m_sr);
    double energy = 0.0;
    for (int c = 0; c < (stereo ? 2 : 1); ++c) {
        irs[c] = resampleIR(irs[c], (double)rate, m_sr);
        if (irs[c].size() > maxLen) {
            irs[c].resize(maxLen);
            const size_t fade = std::min(maxLen, (size_t)(0.005 * m_sr));
            for (size_t i = 0; i < fade; ++i)
                irs[c][maxLen - fade + i] *= 0.5f * (1.0f + std::cos(3.14159265f * (float)(i + 1) / (float)fade));
        }
        for (float v : irs[c]) energy += (double)v * v;
    }
    if (energy <= 0.0) { std::cerr << "[cabinet] IR '" << path << "' is silent" << std::endl; return false; }
    const float norm = (float)(1.0 / std::sqrt(energy / (stereo ? 2.0 : 1.0)));
    for (int c = 0; c < (stereo ? 2 : 1); ++c) for (float& v : irs[c]) v *= norm;
    {   // where its sound starts: the first sample that reaches a tenth of its peak (a blend lines two IRs up by this)
        float pk = 0.0f; for (float v : irs[0]) pk = std::max(pk, std::fabs(v));
        int on = 0; for (size_t i = 0; i < irs[0].size(); ++i) if (std::fabs(irs[0][i]) >= 0.1f * pk) { on = (int)i; break; }
        m_onset.store(on);
    }

    auto k = std::make_unique<Kernel>();
    k->stereoIR = stereo;
    k->taps = irs[0].size();
    k->conv[0].build(irs[0], *m_fft);
    k->conv[1].build(stereo ? irs[1] : irs[0], *m_fft);

    // publish: free what the audio thread retired, swap the new kernel in
    delete m_trash.exchange(nullptr);
    delete m_next.exchange(k.release());   // a never-consumed previous one (stage not running)

    m_irPath = path;
    std::cout << "[cabinet] '" << path << "' " << ch << "ch @" << rate << " Hz -> " << irs[0].size() << " taps @"
              << (int)m_sr << " Hz (" << (1000.0 * irs[0].size() / m_sr) << " ms), zero latency" << std::endl;
    return true;
}

void CabinetEffect::Convolver::build(const std::vector<float>& ir, Fft& fft) {
    head.assign(kP, 0.0f);
    for (int j = 0; j < kP; ++j) head[j] = (size_t)(kP - 1 - j) < ir.size() ? ir[(size_t)(kP - 1 - j)] : 0.0f;   // reversed
    hist.assign(2 * kP, 0.0f);
    histPos = 0;

    const size_t tailLen = ir.size() > (size_t)kP ? ir.size() - kP : 0;
    K = (int)((tailLen + kP - 1) / kP);
    const int B = kP + 1;
    Hre.assign((size_t)K * B, 0.0f); Him.assign((size_t)K * B, 0.0f);
    Xre.assign((size_t)K * B, 0.0f); Xim.assign((size_t)K * B, 0.0f);
    for (int k = 0; k < K; ++k) {
        std::fill(fft.bldIn, fft.bldIn + 2 * kP, 0.0f);
        for (int i = 0; i < kP; ++i) {
            const size_t idx = (size_t)kP + (size_t)k * kP + (size_t)i;
            if (idx < ir.size()) fft.bldIn[i] = ir[idx];
        }
        fftwf_execute_dft_r2c(fft.fwd, fft.bldIn, fft.bldSpec);
        for (int b = 0; b < B; ++b) { Hre[(size_t)k * B + b] = fft.bldSpec[b][0]; Him[(size_t)k * B + b] = fft.bldSpec[b][1]; }
    }
    fdlPos = 0;
    olsIn.assign(2 * kP, 0.0f);
    tailOut.assign(kP, 0.0f);
    yr.assign(B, 0.0f); yi.assign(B, 0.0f);
    blockPos = 0;
}

void CabinetEffect::Convolver::clear() {
    std::fill(hist.begin(), hist.end(), 0.0f);
    std::fill(Xre.begin(), Xre.end(), 0.0f); std::fill(Xim.begin(), Xim.end(), 0.0f);
    std::fill(olsIn.begin(), olsIn.end(), 0.0f);
    std::fill(tailOut.begin(), tailOut.end(), 0.0f);
    histPos = 0; fdlPos = 0; blockPos = 0;
}

float CabinetEffect::Convolver::processSample(float x, Fft& fft) {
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
        std::memcpy(fft.rtIn, olsIn.data(), sizeof(float) * 2 * kP);
        fftwf_execute_dft_r2c(fft.fwd, fft.rtIn, fft.rtSpec);
        float* xr = &Xre[(size_t)fdlPos * B];
        float* xi = &Xim[(size_t)fdlPos * B];
        for (int b = 0; b < B; ++b) { xr[b] = fft.rtSpec[b][0]; xi[b] = fft.rtSpec[b][1]; }
        // Y = sum_k X(block - k) * H_k   (split complex, vectorisable)
        float* Yr = yr.data(); float* Yi = yi.data();
        std::fill(Yr, Yr + B, 0.0f); std::fill(Yi, Yi + B, 0.0f);
        for (int k = 0; k < K; ++k) {
            const int slot = (fdlPos - k + K) % K;
            const float* ar = &Xre[(size_t)slot * B]; const float* ai = &Xim[(size_t)slot * B];
            const float* hr = &Hre[(size_t)k * B];    const float* hi = &Him[(size_t)k * B];
            for (int b = 0; b < B; ++b) {
                Yr[b] += ar[b] * hr[b] - ai[b] * hi[b];
                Yi[b] += ar[b] * hi[b] + ai[b] * hr[b];
            }
        }
        fdlPos = (fdlPos + 1) % K;
        for (int b = 0; b < B; ++b) { fft.rtSpec[b][0] = Yr[b]; fft.rtSpec[b][1] = Yi[b]; }
        fftwf_execute_dft_c2r(fft.inv, fft.rtSpec, fft.rtOut);
        const float inv = 1.0f / (float)(2 * kP);
        for (int i = 0; i < kP; ++i) tailOut[(size_t)i] = fft.rtOut[kP + i] * inv;   // overlap-save: keep the 2nd half
        std::memcpy(olsIn.data(), olsIn.data() + kP, sizeof(float) * kP);
    }
    return y;
}

void CabinetEffect::process(float* buf, size_t n) {
    // take a newly loaded IR (atomic swap; the old kernel is freed off-thread)
    if (Kernel* nk = m_next.exchange(nullptr)) {
        Kernel* old = m_live.exchange(nk);
        if (old) { Kernel* stale = m_trash.exchange(old); (void)stale; }   // stale can only be non-null if two loads raced; loadIR frees trash first
    }
    Kernel* k = m_live.load();
    if (!k) { if (m_gain != 1.0f) for (size_t i = 0; i < 2 * n; ++i) buf[i] *= m_gain; return; }   // no IR: pass-through

    Fft& fft = *m_fft;
    const float wet = m_mix * m_gain, dry = (1.0f - m_mix) * m_gain;
    // Mono-in-stereo (what the amp outputs) with a mono IR: convolve once.
    bool mono = !k->stereoIR;
    if (mono) for (size_t i = 0; i < n; ++i) if (buf[2 * i] != buf[2 * i + 1]) { mono = false; break; }
    // mono -> stereo: the right convolver was idle; give it the left one's state
    // once (same sizes: element copy, no allocation) so it starts in step.
    if (!k->stereoIR && !mono && k->wasMono) k->conv[1] = k->conv[0];
    k->wasMono = mono;
    for (size_t i = 0; i < n; ++i) {
        const float L = buf[2 * i], R = buf[2 * i + 1];
        const float yl = k->conv[0].processSample(L, fft);
        const float yr = mono ? yl : k->conv[1].processSample(R, fft);
        buf[2 * i]     = dry * L + wet * yl;
        buf[2 * i + 1] = dry * R + wet * yr;
    }
}

std::map<std::string, std::string> CabinetEffect::currentSettings() const {
    char b[64];
    std::map<std::string, std::string> out;
    out["ir_path"] = m_irPath;
    sprintf_s(b, "%.9g", m_mix); out["mix"] = b;
    sprintf_s(b, "%.9g", 20.0 * std::log10(std::max(1e-9f, m_gain))); out["output_db"] = b;
    sprintf_s(b, "%.9g", m_maxMs); out["max_length_ms"] = b;
    return out;
}

void CabinetEffect::reset() {
    if (Kernel* k = m_live.load()) { k->conv[0].clear(); k->conv[1].clear(); }
}
