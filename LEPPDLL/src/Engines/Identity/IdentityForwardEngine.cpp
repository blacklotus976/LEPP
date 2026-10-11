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
    size_t rate = kLoopRecordSampleRateAssumed;
    if (auto it = params.find("sample_rate"); it != params.end()) {
        try { int r = std::stoi(it->second); if (r >= 8000 && r <= 384000) rate = (size_t)r; } catch (...) {}
    }
    m_loopRecordBuffer.reserve(kMaxLoopRecordSeconds * rate);   // 60 s at the REAL rate (no allocation while recording)
    // This engine is the bus's consumer: it pulls at the engine (universal) rate.
    if (params.count("sample_rate")) LiveAudioBus::instance().setOutputRate((double)rate);
    return true;
}

void IdentityForwardEngine::renderBuffer(float* output, size_t frameCount, long long) {
    if (monoScratch.size() < frameCount) monoScratch.assign(frameCount, 0.0f);

    // Pull mono samples from the bus (single pull)
    size_t samplesRead = LiveAudioBus::instance().pull(monoScratch.data(), frameCount);
    (void)samplesRead;

    // ── Loop-record capture: append whatever's live right now, by index
    // into the pre-reserved buffer (no allocation on this thread). Once
    // full, just stop -- 60s is already generous for a loop pedal take.
    if (m_loopRecording.load(std::memory_order_relaxed)) {
        size_t cap = m_loopRecordBuffer.capacity();
        if (m_loopRecordBuffer.size() < cap) {
            size_t room = cap - m_loopRecordBuffer.size();
            size_t n = std::min(room, frameCount);
            for (size_t i = 0; i < n; ++i) m_loopRecordBuffer.push_back(monoScratch[i]);
            if (m_loopRecordBuffer.size() >= cap) m_loopRecording.store(false, std::memory_order_relaxed);
        }
    }

    // AVX‑accelerated mono → stereo expansion (live passthrough)
    size_t i = 0;
    for (; i + 7 < frameCount; i += 8) {
        __m256 mono = _mm256_loadu_ps(&monoScratch[i]);
        __m256 lo = _mm256_unpacklo_ps(mono, mono);
        __m256 hi = _mm256_unpackhi_ps(mono, mono);
        _mm256_storeu_ps(&output[2 * i], lo);
        _mm256_storeu_ps(&output[2 * i + 8], hi);
    }
    for (; i < frameCount; ++i) {
        float s = monoScratch[i];
        output[2 * i]     = s;
        output[2 * i + 1] = s;
    }

    // ── Loop playback: mixed ADDITIVELY on top of live passthrough, so
    // playing live over your own loop (the entire point of a loop pedal)
    // just works. Restarts at the end -- "duration, like playing a normal
    // sound file, that just wraps" per spec.
    if (m_loopPlaying.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lock(m_loopMutex); // once per call, not per-sample
        size_t loopLen = m_loopBuffer.size();
        if (loopLen > 0) {
            for (size_t f = 0; f < frameCount; ++f) {
                float s = m_loopBuffer[m_loopPlayPos];
                output[2 * f]     = std::clamp(output[2 * f]     + s, -1.0f, 1.0f);
                output[2 * f + 1] = std::clamp(output[2 * f + 1] + s, -1.0f, 1.0f);
                m_loopPlayPos = (m_loopPlayPos + 1) % loopLen; // wrap == restart at end
            }
        }
    }

    // ── One-shot preview playback (trim popup's "Play Selection") ──────────
    if (m_previewPlaying.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lock(m_previewMutex);
        size_t len = m_previewBuffer.size();
        for (size_t f = 0; f < frameCount && m_previewPos < len; ++f, ++m_previewPos) {
            float s = m_previewBuffer[m_previewPos];
            output[2 * f]     = std::clamp(output[2 * f]     + s, -1.0f, 1.0f);
            output[2 * f + 1] = std::clamp(output[2 * f + 1] + s, -1.0f, 1.0f);
        }
        if (m_previewPos >= len) m_previewPlaying.store(false, std::memory_order_relaxed);
    }
}

void IdentityForwardEngine::startLoopRecording() {
    m_loopRecordBuffer.clear(); // capacity is retained (reserved in init())
    m_loopRecordWritePos = 0;
    m_loopRecording.store(true, std::memory_order_relaxed);
}

std::vector<float> IdentityForwardEngine::stopLoopRecording() {
    m_loopRecording.store(false, std::memory_order_relaxed);
    return m_loopRecordBuffer; // copy out -- the popup owns trimming from here
}

void IdentityForwardEngine::setLoopBuffer(std::vector<float> trimmedMono) {
    bool has = !trimmedMono.empty();
    std::vector<float> old;   // freed AFTER the unlock: render() never waits on a large free
    {
        std::lock_guard<std::mutex> lock(m_loopMutex);
        old.swap(m_loopBuffer);
        m_loopBuffer = std::move(trimmedMono);
        m_loopPlayPos = 0;
        m_hasLoopBuffer.store(has, std::memory_order_relaxed);
        if (!has) m_loopPlaying.store(false, std::memory_order_relaxed);
    }
}

void IdentityForwardEngine::playPreview(std::vector<float> mono) {
    std::vector<float> old;   // freed after the unlock (see setLoopBuffer)
    std::lock_guard<std::mutex> lock(m_previewMutex);
    old.swap(m_previewBuffer);
    m_previewBuffer = std::move(mono);
    m_previewPos = 0;
    m_previewPlaying.store(!m_previewBuffer.empty(), std::memory_order_relaxed);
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