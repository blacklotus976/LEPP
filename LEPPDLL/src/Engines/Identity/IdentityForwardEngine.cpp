// #include "IdentityForwardEngine.h"
// #include "LiveAudioBus.h"
// #include <algorithm>
// #include <cmath>

// bool IdentityForwardEngine::init(const std::string&, const std::map<std::string, std::string>& params) {
//     auto it = params.find("input_trim");
//     if (it != params.end()) { try { inputTrim = std::stof(it->second); } catch (...) {} }
//     LiveAudioBus::instance().configure();   // ensure the bus exists/clean
//     return true;
// }

// void IdentityForwardEngine::renderBuffer(float* output, size_t frameCount, long long) {
//     if (monoScratch.size() < frameCount) monoScratch.assign(frameCount, 0.0f);
//     LiveAudioBus::instance().pull(monoScratch.data(), frameCount);   // mono captured audio (or silence)

//     for (size_t i = 0; i < frameCount; ++i) {
//         float s = std::clamp(monoScratch[i] * inputTrim, -1.0f, 1.0f);
//         output[2 * i]     = s;     // mono → both channels; the amp adds any width
//         output[2 * i + 1] = s;
//     }
// }


#include "IdentityForwardEngine.h"
#include "LiveAudioBus.h"
#include "Win32Panel.h"
#include <immintrin.h>   // AVX
#include <algorithm>
#include <cstring>
#include <iostream>
#include <string>

// ──────────────────────────────────────────────────────────────────────────────
//  IdentityScopePanel – live waveform display (non‑consuming)
// ──────────────────────────────────────────────────────────────────────────────
class IdentityScopePanel : public Win32Panel {
public:
    IdentityScopePanel() = default;

protected:
    void onPaint(HDC dc, int W, int H) override {
        const int mid = H / 2;
        const bool down = m_lDown.load();
        const bool clicked = down && !m_prev;
        const int mx = m_mx.load(), my = m_my.load();
        auto inRect = [&](int x,int y,int w,int h){ return mx>=x&&mx<=x+w&&my>=y&&my<=y+h; };

        fillRect(dc, 0, 0, W, H, RGB(8, 10, 20));

        // Pause button — stops this window's own copy+redraw work. Same as the
        // guitar-input scopes: this panel already lives on its own thread and
        // never touches the audio thread, so this is about GDI/CPU overhead on
        // a loaded machine, not audio latency.
        int pbX = W - 92, pbY = 4, pbW = 84, pbH = 22;
        fillRect(dc, pbX, pbY, pbX+pbW, pbY+pbH, m_paused ? RGB(70,40,20) : RGB(20,40,24));
        frameRect(dc, pbX, pbY, pbX+pbW, pbY+pbH, m_paused ? RGB(200,120,60) : RGB(0,160,90));
        text(dc, pbX+10, pbY+4, m_paused ? "RESUME" : "PAUSE", m_paused ? RGB(255,200,150) : RGB(160,255,190), 12, FW_BOLD);
        if (clicked && inRect(pbX, pbY, pbW, pbH)) m_paused = !m_paused;

        for (int k = 0; k < 5; ++k) {
            int y = k * H / 4;
            COLORREF c = (k == 2) ? RGB(40, 60, 100) : RGB(20, 28, 50);
            HPEN p = CreatePen(PS_SOLID, 1, c);
            HPEN op = (HPEN)SelectObject(dc, p);
            MoveToEx(dc, 0, y, nullptr);
            LineTo(dc, W, y);
            SelectObject(dc, op);
            DeleteObject(p);
        }

        bool live = LiveAudioBus::instance().isActive();
        int N = W;
        if (N > 4096) N = 4096;
        if (N < 16) N = 16;

        if (m_paused) {
            text(dc, W/2 - 40, mid - 8, "PAUSED", RGB(200,150,90), 15, FW_BOLD);
        } else {
            if (m_buf.size() < (size_t)N) m_buf.assign((size_t)N, 0.0f);
            LiveAudioBus::instance().peekLatest(m_buf.data(), (size_t)N);

            HPEN pen = CreatePen(PS_SOLID, 1, RGB(0, 220, 255));
            HPEN oldPen = (HPEN)SelectObject(dc, pen);
            for (int x = 0; x < W; ++x) {
                int idx = (int)((float)x / (float)(W - 1) * (float)(N - 1));
                float s = std::clamp(m_buf[idx], -1.0f, 1.0f);   // clamp only for display
                int y = mid - (int)(s * (mid - 6));
                if (x == 0) MoveToEx(dc, x, y, nullptr);
                else LineTo(dc, x, y);
            }
            SelectObject(dc, oldPen);
            DeleteObject(pen);
        }

        char hdr[80];
        sprintf_s(hdr, "IDENTITY  %s  |  window: %d samples",
                  live ? "● LIVE" : "○ idle", N);
        text(dc, 10, 10, hdr, live ? RGB(120, 235, 180) : RGB(150, 160, 180), 14, FW_BOLD);
        text(dc, 10, H - 20,
             "Close this window to hide the scope – audio continues",
             RGB(70, 90, 130), 11);
        m_prev = down;
    }

private:
    std::vector<float> m_buf;
    bool m_prev = false;
    bool m_paused = false;
};

// ──────────────────────────────────────────────────────────────────────────────
//  IdentityForwardEngine implementation – pure passthrough
// ──────────────────────────────────────────────────────────────────────────────

// ★★★ ADD THESE TWO LINES ★★★
IdentityForwardEngine::IdentityForwardEngine() = default;
IdentityForwardEngine::~IdentityForwardEngine() = default;

bool IdentityForwardEngine::init(const std::map<std::string, std::string>& params) {
    

    
    
        auto boolp = [&](const std::string& k, bool d) {
        auto it = params.find(k);
        if (it == params.end()) return d;
        std::string v = it->second;
        std::transform(v.begin(), v.end(), v.begin(), ::tolower);
        return !(v == "0" || v == "false" || v == "no" || v == "off");
    };

    

    LiveAudioBus::instance().configure();
    double rate = 48000.0;
    if (auto it = params.find("sample_rate"); it != params.end()) {
        try { int r = std::stoi(it->second); if (r >= 8000 && r <= 384000) rate = (double)r; } catch (...) {}
    }
    // This engine is the bus's consumer: it pulls at the engine (universal) rate.
    if (params.count("sample_rate")) LiveAudioBus::instance().setOutputRate(rate);
    return true;
}

void IdentityForwardEngine::renderBuffer(float* output, size_t frameCount, long long) {
    if (monoScratch.size() < frameCount) monoScratch.assign(frameCount, 0.0f);

    // Pull mono samples from the bus (single pull)
    size_t samplesRead = LiveAudioBus::instance().pull(monoScratch.data(), frameCount);
    (void)samplesRead;
    {
        float peak = 0.0f;
        const size_t step = std::max<size_t>(1, frameCount / 32);
        for (size_t k = 0; k < frameCount; ++k) {
            peak = std::max(peak, std::fabs(monoScratch[k]));
            if (k % step == 0) { m_liveScope[m_liveScopePos] = monoScratch[k]; m_liveScopePos = (m_liveScopePos + 1) % fxui::kScopePoints; }
        }
        m_livePeak = peak;
    }

    // AVX‑accelerated mono → stereo expansion (live passthrough)
    size_t i = 0;
    for (; i + 7 < frameCount; i += 8) {
        // unpacklo/hi work inside each 128-bit half: lo = a0a0 a1a1 | a4a4 a5a5,
        // hi = a2a2 a3a3 | a6a6 a7a7. Storing them as they are put the samples in
        // the order 0 1 4 5 2 3 6 7 -- a scrambled wave = harsh fizz on every note
        // (silence stayed silent). The two halves are put back in order first.
        __m256 mono = _mm256_loadu_ps(&monoScratch[i]);
        __m256 lo = _mm256_unpacklo_ps(mono, mono);
        __m256 hi = _mm256_unpackhi_ps(mono, mono);
        _mm256_storeu_ps(&output[2 * i],     _mm256_permute2f128_ps(lo, hi, 0x20));   // a0a0 a1a1 a2a2 a3a3
        _mm256_storeu_ps(&output[2 * i + 8], _mm256_permute2f128_ps(lo, hi, 0x31));   // a4a4 a5a5 a6a6 a7a7
    }
    for (; i < frameCount; ++i) {
        float s = monoScratch[i];
        output[2 * i]     = s;
        output[2 * i + 1] = s;
    }

}

bool IdentityForwardEngine::createScreen() {
    showScope(true);
    return true;
}

void IdentityForwardEngine::destroyScreen() {
    showScope(false);
}

void IdentityForwardEngine::showScope(bool show) {
    if (show && !m_scopePanel) {
        m_scopePanel = std::make_unique<IdentityScopePanel>();
        m_scopePanel->start("Identity Forward – Live Input Scope", 780, 300);
        m_scopeVisible = true;
    } else if (!show && m_scopePanel) {
        m_scopePanel->stop();
        m_scopePanel.reset();
        m_scopeVisible = false;
    }
}

bool IdentityForwardEngine::isScopeVisible() const {
    return m_scopeVisible.load();
}

void IdentityForwardEngine::shutdown() {
    showScope(false);
}

// ─── Raylib screen: lepp_fxui.exe "scope" ────────────────────────────────────
bool IdentityForwardEngine::createRaylibScreen() {
    return fxpanel::open(m_ui, this, "scope", "LEPP Live Input", {},
        [this](fxui::Shared& s) {
            const int pos = m_liveScopePos;
            for (int i = 0; i < fxui::kScopePoints; ++i) s.scope[i] = m_liveScope[(pos + i) % fxui::kScopePoints];
            s.meterIn = s.meterOut = m_livePeak;
        });
}
