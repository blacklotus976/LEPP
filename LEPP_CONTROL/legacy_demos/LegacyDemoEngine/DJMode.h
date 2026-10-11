#pragma once

#include <Windows.h>
#include <Audioclient.h>
#include <mmdeviceapi.h>
#include <functional>
#include <atomic>
#include <thread>
#include <vector>
#include <set>
#include <memory>
#include <string>
#include <cmath>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <mutex>
#include <cstdint>
#include <fftw3.h>

#pragma comment(lib, "d2d1.lib")

#define LEPP_DJ_MODE_EXTRA_UI

static constexpr int DJ_SPEC_BARS  = 64;
static constexpr int DJ_MIDI_MIN   = 21;   // A0
static constexpr int DJ_MIDI_MAX   = 108;  // C8
static constexpr int DJ_WIN_W      = 980;
static constexpr int DJ_WIN_H      = 660;

class DJModeHandler {
public:
    using NoteCallback = std::function<void(const std::string& noteName, bool isOn)>;

    // Toggle: true = system loopback mix (default), false = label shows per-stream mode
    bool m_captureAllStreams = true;

    DJModeHandler() = default;
    ~DJModeHandler() { shutdown(); }

    bool init(int sampleRate, int bufferFrames, NoteCallback callback) {
        m_sampleRate   = sampleRate;
        m_bufferFrames = bufferFrames;
        m_noteCallback = callback;

        IMMDeviceEnumerator* pEnum = nullptr;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr,
                                      CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&pEnum);
        if (FAILED(hr)) { std::cerr << "[DJ] No enumerator\n"; return false; }
        hr = pEnum->GetDefaultAudioEndpoint(eRender, eConsole, &m_pDevice);
        pEnum->Release();
        if (FAILED(hr)) { std::cerr << "[DJ] No default output\n"; return false; }

        hr = m_pDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&m_pAudioClient);
        if (FAILED(hr)) { std::cerr << "[DJ] Activate failed\n"; return false; }

        WAVEFORMATEX* pFmt = nullptr;
        hr = m_pAudioClient->GetMixFormat(&pFmt);
        if (FAILED(hr)) { std::cerr << "[DJ] GetMixFormat failed\n"; return false; }

        hr = m_pAudioClient->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                        AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                        0, 0, pFmt, nullptr);
        CoTaskMemFree(pFmt);
        if (FAILED(hr)) { std::cerr << "[DJ] Initialize failed\n"; return false; }

        m_hEvent = CreateEvent(nullptr, FALSE, FALSE, nullptr);
        m_pAudioClient->SetEventHandle(m_hEvent);
        hr = m_pAudioClient->GetService(__uuidof(IAudioCaptureClient), (void**)&m_pCaptureClient);
        if (FAILED(hr)) { std::cerr << "[DJ] GetService failed\n"; return false; }

        m_fftSize   = 4096;
        m_fftInput  = (float*)fftwf_malloc(sizeof(float) * m_fftSize);
        m_fftOutput = (fftwf_complex*)fftwf_malloc(sizeof(fftwf_complex) * (m_fftSize / 2 + 1));
        m_fftPlan   = fftwf_plan_dft_r2c_1d(m_fftSize, m_fftInput, m_fftOutput, FFTW_ESTIMATE);
        if (!m_fftPlan) { std::cerr << "[DJ] FFT plan failed\n"; return false; }

        m_ringBuf.assign(m_fftSize, 0.0f);
        m_noteEnergy.assign(128, 0.0f);
        m_noteActive.assign(128, false);
        m_noteHold.assign(128, 0);

        hr = m_pAudioClient->Start();
        if (FAILED(hr)) { std::cerr << "[DJ] Start failed\n"; return false; }

        m_captureRunning = true;
        m_captureThread  = std::thread(&DJModeHandler::captureLoop, this);
        std::cout << "[DJ] Ready – press Play\n";

#ifdef LEPP_DJ_MODE_EXTRA_UI
        startExtraWindow();
#endif
        return true;
    }

    void startProcessing() { m_processActive = true; }
    void stopProcessing()  {
        m_processActive = false;
        // release all active notes
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m) {
            if (m_noteActive[m]) {
                m_noteActive[m] = false;
                if (m_noteCallback) m_noteCallback(midiToNoteName(m), false);
            }
        }
        std::lock_guard<std::mutex> lk(m_noteMutex);
        m_currentActiveNotes.clear();
    }
    bool isProcessing()   const { return m_processActive; }
    bool isInitialized()  const { return m_captureRunning; }

    float getCurrentRMS()   const { return m_currentRMS.load(); }
    float getCurrentPitch() const { return m_currentPitch.load(); }
    float getEstimatedBPM() const { return m_estimatedBPM.load(); }

    void getMagnitudes(std::vector<float>& out) const {
        std::lock_guard<std::mutex> lk(m_magMutex);
        out = m_lastMagnitudes;
    }
    void getLastWaveform(std::vector<float>& out, size_t maxSamples = 2048) const {
        std::lock_guard<std::mutex> lk(m_waveMutex);
        out = m_lastWaveform;
        if (out.size() > maxSamples) out.resize(maxSamples);
    }
    std::vector<int> getActiveNotes() const {
        std::lock_guard<std::mutex> lk(m_noteMutex);
        return std::vector<int>(m_currentActiveNotes.begin(), m_currentActiveNotes.end());
    }

    void shutdown() {
        stopProcessing();
        m_captureRunning = false;
        if (m_hEvent) SetEvent(m_hEvent);
        if (m_captureThread.joinable()) m_captureThread.join();
        if (m_pAudioClient)  m_pAudioClient->Stop();
        if (m_pCaptureClient){ m_pCaptureClient->Release(); m_pCaptureClient = nullptr; }
        if (m_pAudioClient)  { m_pAudioClient->Release();  m_pAudioClient  = nullptr; }
        if (m_pDevice)       { m_pDevice->Release();       m_pDevice       = nullptr; }
        if (m_hEvent)        { CloseHandle(m_hEvent);      m_hEvent        = nullptr; }
        if (m_fftPlan)  fftwf_destroy_plan(m_fftPlan);
        if (m_fftInput) fftwf_free(m_fftInput);
        if (m_fftOutput)fftwf_free(m_fftOutput);
        m_fftPlan = nullptr; m_fftInput = nullptr; m_fftOutput = nullptr;
#ifdef LEPP_DJ_MODE_EXTRA_UI
        stopExtraWindow();
#endif
    }

private:

    // -------------------------------------------------------------------------
    // Helpers
    // -------------------------------------------------------------------------
    static const char* pitchName(int pc) {
        static const char* names[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
        return names[pc & 11];
    }
    static std::string midiToNoteName(int midi) {
        return "note_" + std::string(pitchName(midi % 12)) + std::to_string(midi / 12 - 1);
    }
    static float midiToFreq(int midi) {
        return 440.0f * std::pow(2.0f, (midi - 69) / 12.0f);
    }
    static bool isBlackKey(int midi) {
        static const bool b[] = {false,true,false,true,false,false,true,false,true,false,true,false};
        return b[midi % 12];
    }

    // -------------------------------------------------------------------------
    // Capture loop – fills ring buffer and triggers analysis
    // -------------------------------------------------------------------------
    void captureLoop() {
        while (m_captureRunning) {
            if (WaitForSingleObject(m_hEvent, 50) == WAIT_TIMEOUT) continue;
            if (!m_captureRunning) break;

            BYTE*  pData      = nullptr;
            UINT32 framesRead = 0;
            DWORD  flags      = 0;
            HRESULT hr = m_pCaptureClient->GetBuffer(&pData, &framesRead, &flags, nullptr, nullptr);
            if (FAILED(hr) || !pData || framesRead == 0) {
                if (SUCCEEDED(hr)) m_pCaptureClient->ReleaseBuffer(0);
                continue;
            }

            auto* f = reinterpret_cast<float*>(pData);
            std::vector<float> mono(framesRead);
            for (UINT32 i = 0; i < framesRead; ++i)
                mono[i] = (f[i * 2] + f[i * 2 + 1]) * 0.5f;

            m_pCaptureClient->ReleaseBuffer(framesRead);

            // Store waveform for display
            {
                std::lock_guard<std::mutex> lk(m_waveMutex);
                m_lastWaveform = mono;
                if (m_lastWaveform.size() > 4096) m_lastWaveform.resize(4096);
            }

            // Push into ring buffer
            for (float s : mono) {
                m_ringBuf[m_ringHead] = s;
                m_ringHead = (m_ringHead + 1) % m_fftSize;
                if (m_ringHead == 0) m_ringFull = true;
            }

            if (m_ringFull && m_processActive)
                analyseBuffer();
        }
    }

    // -------------------------------------------------------------------------
    // FFT + polyphonic note detection
    // -------------------------------------------------------------------------
    void analyseBuffer() {
        // Copy ring in chronological order with Hann window
        for (int i = 0; i < m_fftSize; ++i) {
            int idx = (m_ringHead + i) % m_fftSize;
            float w = 0.5f * (1.0f - std::cos(2.0f * (float)M_PI * i / (m_fftSize - 1)));
            m_fftInput[i] = m_ringBuf[idx] * w;
        }
        fftwf_execute(m_fftPlan);

        int numBins = m_fftSize / 2 + 1;
        std::vector<float> mag(numBins);
        for (int i = 0; i < numBins; ++i)
            mag[i] = std::sqrt(m_fftOutput[i][0] * m_fftOutput[i][0]
                             + m_fftOutput[i][1] * m_fftOutput[i][1]);

        {
            std::lock_guard<std::mutex> lk(m_magMutex);
            m_lastMagnitudes = mag;
        }

        // RMS from spectrum
        double rmsSum = 0.0;
        for (int i = 1; i < numBins; ++i) rmsSum += (double)mag[i] * mag[i];
        float rms = (float)std::sqrt(rmsSum / numBins) * 0.01f;
        m_currentRMS = rms;
        updateBeatTracking(rms);

        // ---- Per-MIDI-note harmonic scoring (all 12 chromatic notes, all octaves) ----
        // Weights for harmonics 1..5
        static const float hw[] = {1.0f, 0.55f, 0.35f, 0.25f, 0.18f};

        float maxScore = 1e-9f;
        std::vector<float> scores(128, 0.0f);

        for (int midi = DJ_MIDI_MIN; midi <= DJ_MIDI_MAX; ++midi) {
            float f0 = midiToFreq(midi);
            float score = 0.0f;
            for (int h = 1; h <= 5; ++h) {
                float fh = f0 * h;
                if (fh >= m_sampleRate * 0.5f) break;
                int bin = (int)std::round(fh * m_fftSize / m_sampleRate);
                if (bin >= numBins) break;
                // Take max of ±1 bin to handle slight detuning
                float e = mag[bin];
                if (bin > 0)         e = std::max(e, mag[bin - 1]);
                if (bin + 1 < numBins) e = std::max(e, mag[bin + 1]);
                score += e * hw[h - 1];
            }
            score *= 0.0015f;
            scores[midi] = score;
            if (score > maxScore) maxScore = score;
        }

        // Silence gate — if nothing is playing, clear everything fast
        if (maxScore < 0.003f) {
            for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m) {
                m_noteEnergy[m] = 0.0f;
                if (m_noteActive[m]) {
                    m_noteActive[m] = false;
                    if (m_noteCallback) m_noteCallback(midiToNoteName(m), false);
                }
            }
            std::lock_guard<std::mutex> lk(m_noteMutex);
            m_currentActiveNotes.clear();
            m_currentPitch = 0.0f;
            return;
        }

        // Smooth energy per note (fast attack, slower release)
        static const float ATK = 0.55f, REL = 0.30f;
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m) {
            float alpha = (scores[m] > m_noteEnergy[m]) ? ATK : REL;
            m_noteEnergy[m] = m_noteEnergy[m] * (1.0f - alpha) + scores[m] * alpha;
        }

        // Collect candidates: must exceed absolute floor AND be ≥20% of dominant
        static const float ABS_ON  = 0.006f;
        static const float ABS_OFF = 0.003f;
        static const float REL_ON  = 0.20f;
        static const float REL_OFF = 0.10f;

        // Build candidate set with NMS (suppress within ±2 semitones of a stronger note)
        struct Cand { int midi; float e; };
        std::vector<Cand> cands;
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m) {
            float e = m_noteEnergy[m];
            if (e >= ABS_ON && e >= maxScore * REL_ON)
                cands.push_back({m, e});
        }
        std::sort(cands.begin(), cands.end(), [](auto& a, auto& b){ return a.e > b.e; });

        std::vector<Cand> filtered;
        filtered.reserve(8);
        for (auto& c : cands) {
            bool dominated = false;
            for (auto& f : filtered)
                if (std::abs(c.midi - f.midi) <= 2) { dominated = true; break; }
            if (!dominated) { filtered.push_back(c); if (filtered.size() >= 8) break; }
        }

        std::set<int> wantActive;
        for (auto& c : filtered) wantActive.insert(c.midi);

        // Decrement hold counters
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m)
            if (m_noteHold[m] > 0) --m_noteHold[m];

        // Fire callbacks for state transitions
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m) {
            bool want = wantActive.count(m) > 0;
            float e = m_noteEnergy[m];

            if (!m_noteActive[m] && want) {
                m_noteActive[m] = true;
                m_noteHold[m]   = 3; // ~35ms minimum on
                if (m_noteCallback) m_noteCallback(midiToNoteName(m), true);
            } else if (m_noteActive[m] && !want && m_noteHold[m] == 0) {
                // Only turn off if below both thresholds
                if (e < ABS_OFF || e < maxScore * REL_OFF) {
                    m_noteActive[m] = false;
                    if (m_noteCallback) m_noteCallback(midiToNoteName(m), false);
                }
            }
        }

        // Dominant pitch
        float maxE = 0.0f; int dominant = -1;
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m)
            if (m_noteEnergy[m] > maxE) { maxE = m_noteEnergy[m]; dominant = m; }
        m_currentPitch = (dominant >= 0) ? midiToFreq(dominant) : 0.0f;

        {
            std::lock_guard<std::mutex> lk(m_noteMutex);
            m_currentActiveNotes.clear();
            for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m)
                if (m_noteActive[m]) m_currentActiveNotes.insert(m);
        }
    }

    void updateBeatTracking(float rms) {
        m_rmsHistory.push_back(rms);
        if ((int)m_rmsHistory.size() > 128) m_rmsHistory.erase(m_rmsHistory.begin());
        if ((int)m_rmsHistory.size() < 64) return;

        int minLag = std::max(1, (int)(m_sampleRate / 200.0f / m_bufferFrames));
        int maxLag = std::min((int)m_rmsHistory.size(), (int)(m_sampleRate / 60.0f / m_bufferFrames));
        float bestCorr = 0.0f; int bestLag = 0;
        for (int lag = minLag; lag < maxLag; ++lag) {
            float c = 0.0f;
            for (size_t i = lag; i < m_rmsHistory.size(); ++i)
                c += m_rmsHistory[i] * m_rmsHistory[i - lag];
            if (c > bestCorr) { bestCorr = c; bestLag = lag; }
        }
        if (bestLag > 0) {
            float bpm = 60.0f / (bestLag * (float)m_bufferFrames / m_sampleRate);
            bpm = std::max(60.0f, std::min(200.0f, bpm));
            m_estimatedBPM = bpm;
        }
    }

    // =========================================================================
#ifdef LEPP_DJ_MODE_EXTRA_UI
    // =========================================================================

    void startExtraWindow() {
        m_extraWindowThread = std::thread([this]() {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

            WNDCLASSEXA wc = {};
            wc.cbSize      = sizeof(wc);
            wc.hInstance   = GetModuleHandle(nullptr);
            wc.lpszClassName = "DJModeWin_v3";
            wc.hCursor     = LoadCursor(nullptr, IDC_ARROW);
            wc.hbrBackground = nullptr;
            wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
                DJModeHandler* p = nullptr;
                if (msg == WM_NCCREATE) {
                    p = reinterpret_cast<DJModeHandler*>(reinterpret_cast<CREATESTRUCT*>(lp)->lpCreateParams);
                    SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
                } else {
                    p = reinterpret_cast<DJModeHandler*>(GetWindowLongPtr(hwnd, GWLP_USERDATA));
                }
                return p ? p->windowProc(hwnd, msg, wp, lp) : DefWindowProc(hwnd, msg, wp, lp);
            };
            RegisterClassExA(&wc);

            m_extraWindowHwnd = CreateWindowExA(
                0, "DJModeWin_v3", "LEPP – DJ Mode Analyser",
                WS_OVERLAPPEDWINDOW,
                CW_USEDEFAULT, CW_USEDEFAULT, DJ_WIN_W, DJ_WIN_H,
                nullptr, nullptr, wc.hInstance, this);

            if (m_extraWindowHwnd) {
                SetTimer(m_extraWindowHwnd, 1, 16, nullptr); // ~60 fps
                ShowWindow(m_extraWindowHwnd, SW_SHOW);
                MSG msg;
                while (m_extraWindowRunning && GetMessage(&msg, nullptr, 0, 0)) {
                    TranslateMessage(&msg);
                    DispatchMessage(&msg);
                }
            }
            CoUninitialize();
        });
    }

    LRESULT windowProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_TIMER:      InvalidateRect(hwnd, nullptr, FALSE); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_DESTROY:
            KillTimer(hwnd, 1);
            m_extraWindowRunning = false;
            PostQuitMessage(0);
            return 0;
        case WM_PAINT: paintWindow(hwnd); return 0;
        default:       return DefWindowProc(hwnd, msg, wp, lp);
        }
    }

    // ---- Top-level paint dispatcher ----------------------------------------
    void paintWindow(HWND hwnd) {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int W = rc.right, H = rc.bottom;

        HDC   mem   = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, W, H);
        HBITMAP old = (HBITMAP)SelectObject(mem, bmp);

        // Background
        fillRect(mem, 0, 0, W, H, RGB(8, 10, 22));

        int y = 8, x0 = 10, x1 = W - 10;

        // ---- Header bar ----
        fillRect(mem, x0, y, x1, y + 26, RGB(12, 18, 40));
        drawRect(mem, x0, y, x1, y + 26, RGB(0, 80, 160));
        {
            const char* modeStr = m_captureAllStreams ? "SYSTEM MIX" : "PER-STREAM";
            const char* stateStr = m_processActive.load() ? "LIVE" : "PAUSED";
            char hdr[128];
            sprintf_s(hdr, "  DJ MODE ANALYSER   %s   [ %s ]", modeStr, stateStr);
            HFONT f = makeFont(mem, 15, FW_BOLD, "Consolas");
            SetTextColor(mem, m_processActive.load() ? RGB(0, 210, 255) : RGB(120, 140, 180));
            TextOutA(mem, x0 + 8, y + 5, hdr, (int)strlen(hdr));
            DeleteObject(f);
        }
        y += 32;

        // ---- Waveform ----
        sectionLabel(mem, x0, y, "WAVEFORM");
        y += 16;
        paintWaveform(mem, x0, y, x1 - 22, y + 90);
        paintRMSMeter(mem, x1 - 18, y, x1, y + 90);
        y += 96;

        // ---- Spectrum ----
        sectionLabel(mem, x0, y, "SPECTRUM  (log scale, 20 Hz – 20 kHz)");
        y += 16;
        paintSpectrum(mem, x0, y, x1, y + 155);
        y += 161;

        // ---- Active notes ----
        paintNotesPanel(mem, x0, y, x1, y + 62);
        y += 68;

        // ---- Mini piano ----
        sectionLabel(mem, x0, y, "KEYBOARD  (A0 – C8)");
        y += 16;
        paintMiniPiano(mem, x0, y, x1, y + 68);
        y += 74;

        // ---- Bottom info ----
        {
            char info[200];
            sprintf_s(info, "  RMS %.4f   PITCH %.1f Hz   BPM %.1f   NOTES %d",
                      getCurrentRMS(), getCurrentPitch(), getEstimatedBPM(),
                      (int)getActiveNotes().size());
            HFONT f = makeFont(mem, 13, FW_NORMAL, "Consolas");
            SetTextColor(mem, RGB(70, 90, 130));
            TextOutA(mem, x0, H - 20, info, (int)strlen(info));
            DeleteObject(f);
        }

        BitBlt(hdc, 0, 0, W, H, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
    }

    // ---- GDI helpers --------------------------------------------------------
    static void fillRect(HDC dc, int x0, int y0, int x1, int y1, COLORREF c) {
        RECT r = { x0, y0, x1, y1 };
        HBRUSH b = CreateSolidBrush(c);
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
    static void drawRect(HDC dc, int x0, int y0, int x1, int y1, COLORREF c) {
        HPEN p = CreatePen(PS_SOLID, 1, c);
        HPEN op = (HPEN)SelectObject(dc, p);
        HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, x0, y0, x1, y1);
        SelectObject(dc, op); SelectObject(dc, ob);
        DeleteObject(p);
    }
    static HFONT makeFont(HDC dc, int h, int weight, const char* face) {
        HFONT f = CreateFontA(h, 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
        SelectObject(dc, f);
        SetBkMode(dc, TRANSPARENT);
        return f;
    }
    static void sectionLabel(HDC dc, int x, int y, const char* txt) {
        HFONT f = makeFont(dc, 12, FW_BOLD, "Consolas");
        SetTextColor(dc, RGB(40, 65, 120));
        TextOutA(dc, x, y, txt, (int)strlen(txt));
        DeleteObject(f);
    }

    // ---- Waveform panel -----------------------------------------------------
    void paintWaveform(HDC dc, int x0, int y0, int x1, int y1) {
        fillRect(dc, x0, y0, x1, y1, RGB(5, 7, 18));
        drawRect(dc, x0, y0, x1, y1, RGB(18, 30, 60));

        std::vector<float> wave;
        getLastWaveform(wave, (size_t)(x1 - x0 - 4));
        if (wave.empty()) return;

        int midY = (y0 + y1) / 2, halfH = (y1 - y0) / 2 - 3;
        int W = x1 - x0 - 4;

        // Centre line
        HPEN cp = CreatePen(PS_SOLID, 1, RGB(18, 32, 65));
        SelectObject(dc, cp);
        MoveToEx(dc, x0 + 2, midY, nullptr); LineTo(dc, x1 - 2, midY);
        DeleteObject(cp);

        HPEN wp = CreatePen(PS_SOLID, 1, RGB(0, 170, 255));
        SelectObject(dc, wp);
        bool first = true;
        for (int i = 0; i < (int)wave.size(); ++i) {
            int px = x0 + 2 + i * W / (int)wave.size();
            float v = std::max(-1.0f, std::min(1.0f, wave[i]));
            int py = midY - (int)(v * halfH);
            py = std::max(y0 + 2, std::min(y1 - 2, py));
            if (first) { MoveToEx(dc, px, py, nullptr); first = false; }
            else        LineTo(dc, px, py);
        }
        DeleteObject(wp);
    }

    // ---- RMS bar meter ------------------------------------------------------
    void paintRMSMeter(HDC dc, int x0, int y0, int x1, int y1) {
        fillRect(dc, x0, y0, x1, y1, RGB(5, 7, 18));
        float rms   = std::min(1.0f, getCurrentRMS() * 12.0f);
        int   totalH = y1 - y0 - 4;
        int   fillH  = (int)(rms * totalH);
        // Colour: green → yellow → red
        int r = (int)(255.0f * std::min(1.0f, rms * 2.0f));
        int g = (int)(255.0f * std::min(1.0f, 2.0f - rms * 2.0f));
        g = std::max(0, g);
        fillRect(dc, x0 + 2, y1 - 2 - fillH, x1 - 2, y1 - 2, RGB(r, g, 0));
        drawRect(dc, x0, y0, x1, y1, RGB(18, 30, 60));
    }

    // ---- Spectrum bars ------------------------------------------------------
    void paintSpectrum(HDC dc, int x0, int y0, int x1, int y1) {
        fillRect(dc, x0, y0, x1, y1, RGB(5, 7, 18));
        drawRect(dc, x0, y0, x1, y1, RGB(18, 30, 60));

        std::vector<float> mags;
        getMagnitudes(mags);
        if (mags.empty()) return;

        int W = x1 - x0 - 4, H = y1 - y0 - 4;
        float logMin = std::log10(20.0f), logMax = std::log10(20000.0f);

        float maxMag = 1e-9f;
        for (auto m : mags) if (m > maxMag) maxMag = m;

        int gap = 1;
        float barWf = (float)(W - DJ_SPEC_BARS * gap) / DJ_SPEC_BARS;
        int   barW  = std::max(1, (int)barWf);

        for (int b = 0; b < DJ_SPEC_BARS; ++b) {
            float lf0 = logMin + (float)b       / DJ_SPEC_BARS * (logMax - logMin);
            float lf1 = logMin + (float)(b + 1) / DJ_SPEC_BARS * (logMax - logMin);
            int bin0 = (int)(std::pow(10.0f, lf0) * m_fftSize / m_sampleRate);
            int bin1 = (int)(std::pow(10.0f, lf1) * m_fftSize / m_sampleRate);
            bin0 = std::max(0, std::min((int)mags.size() - 1, bin0));
            bin1 = std::max(bin0 + 1, std::min((int)mags.size(), bin1));

            float peak = 0.0f;
            for (int i = bin0; i < bin1; ++i) peak = std::max(peak, mags[i]);

            float db   = 20.0f * std::log10(peak / maxMag + 1e-10f);
            float norm = std::max(0.0f, (db + 70.0f) / 70.0f);
            int   bH   = (int)(norm * H);

            int bx0 = x0 + 2 + b * (barW + gap);
            int bx1 = bx0 + barW;
            int by0 = y1 - 2 - bH;
            int by1 = y1 - 2;

            // Colour gradient: dark-blue → cyan → green → yellow → red
            COLORREF col;
            if      (norm < 0.25f) { int v = (int)(norm * 4 * 255); col = RGB(0, v / 2, 180 + v / 5); }
            else if (norm < 0.50f) { int v = (int)((norm - 0.25f) * 4 * 255); col = RGB(0, 140 + v / 2, 255 - v); }
            else if (norm < 0.75f) { int v = (int)((norm - 0.50f) * 4 * 255); col = RGB(v, 255, 0); }
            else                   { int v = (int)((norm - 0.75f) * 4 * 255); col = RGB(255, 255 - v, 0); }

            fillRect(dc, bx0, by0, bx1, by1, col);
        }

        // Frequency guide lines + labels
        static const float freqs[] = {50,100,250,500,1000,2000,5000,10000};
        HFONT lf = makeFont(dc, 11, FW_NORMAL, "Consolas");
        SetTextColor(dc, RGB(38, 55, 95));
        for (float fl : freqs) {
            float nx = (std::log10(fl) - logMin) / (logMax - logMin);
            int   gx = x0 + 2 + (int)(nx * W);
            if (gx < x0 + 2 || gx > x1 - 2) continue;
            HPEN gp = CreatePen(PS_DOT, 1, RGB(20, 28, 52));
            SelectObject(dc, gp);
            MoveToEx(dc, gx, y0 + 2, nullptr); LineTo(dc, gx, y1 - 2);
            DeleteObject(gp);
            char buf[12];
            if (fl >= 1000.0f) sprintf_s(buf, "%.0fk", fl / 1000.0f);
            else                sprintf_s(buf, "%.0f", fl);
            TextOutA(dc, gx + 2, y1 - 14, buf, (int)strlen(buf));
        }
        DeleteObject(lf);

        // Overlay active-note tick marks on spectrum
        std::vector<int> activeN = getActiveNotes();
        for (int midi : activeN) {
            float f0 = midiToFreq(midi);
            if (f0 < 20.0f || f0 > 20000.0f) continue;
            float nx = (std::log10(f0) - logMin) / (logMax - logMin);
            int   tx = x0 + 2 + (int)(nx * W);
            HPEN tp = CreatePen(PS_SOLID, 2, RGB(0, 240, 160));
            SelectObject(dc, tp);
            MoveToEx(dc, tx, y0 + 2, nullptr); LineTo(dc, tx, y0 + 12);
            DeleteObject(tp);
        }
    }

    // ---- Active notes panel -------------------------------------------------
    void paintNotesPanel(HDC dc, int x0, int y0, int x1, int y1) {
        fillRect(dc, x0, y0, x1, y1, RGB(10, 14, 32));
        drawRect(dc, x0, y0, x1, y1, RGB(0, 90, 190));

        std::vector<int> notes = getActiveNotes();
        std::string chord;
        for (int m : notes) {
            if (!chord.empty()) chord += "  ";
            chord += std::string(pitchName(m % 12)) + std::to_string(m / 12 - 1);
        }
        if (chord.empty()) chord = "—";

        HFONT sf = makeFont(dc, 12, FW_NORMAL, "Consolas");
        SetTextColor(dc, RGB(45, 65, 110));
        TextOutA(dc, x0 + 8, y0 + 5, "DETECTED NOTES", 14);
        DeleteObject(sf);

        HFONT bf = makeFont(dc, 30, FW_BOLD, "Consolas");
        SetTextColor(dc, notes.empty() ? RGB(35, 45, 75) : RGB(0, 235, 175));
        TextOutA(dc, x0 + 8, y0 + 20, chord.c_str(), (int)chord.size());
        DeleteObject(bf);
    }

    // ---- Mini piano keyboard ------------------------------------------------
    void paintMiniPiano(HDC dc, int x0, int y0, int x1, int y1) {
        fillRect(dc, x0, y0, x1, y1, RGB(5, 7, 18));

        std::vector<int> activeN = getActiveNotes();
        std::set<int>    activeS(activeN.begin(), activeN.end());

        // Count white keys in range to compute width
        int totalWhite = 0;
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m)
            if (!isBlackKey(m)) totalWhite++;

        int W   = x1 - x0 - 2;
        float kw = (float)W / totalWhite;
        int wH  = y1 - y0 - 2;
        int bH  = (int)(wH * 0.60f);
        int bW  = std::max(2, (int)(kw * 0.58f));

        // Pass 1: white keys
        int wi = 0;
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m) {
            if (isBlackKey(m)) continue;
            int kx0 = x0 + 1 + (int)(wi * kw);
            int kx1 = kx0 + (int)kw - 1;
            COLORREF col = activeS.count(m) ? RGB(0, 215, 155) : RGB(215, 218, 228);
            fillRect(dc, kx0, y0 + 1, kx1, y1 - 1, col);
            HPEN kp = CreatePen(PS_SOLID, 1, RGB(28, 30, 45));
            SelectObject(dc, kp);
            Rectangle(dc, kx0, y0 + 1, kx1, y1 - 1);
            DeleteObject(kp);
            wi++;
        }

        // Pass 2: black keys (overlay)
        wi = 0;
        for (int m = DJ_MIDI_MIN; m <= DJ_MIDI_MAX; ++m) {
            if (!isBlackKey(m)) { wi++; continue; }
            // sits at (wi-1)*kw + kw*0.67 from left
            int kx0 = x0 + 1 + (int)((wi - 1) * kw + kw * 0.67f) - bW / 2;
            int kx1 = kx0 + bW;
            COLORREF col = activeS.count(m) ? RGB(0, 165, 110) : RGB(18, 18, 24);
            fillRect(dc, kx0, y0 + 1, kx1, y0 + 1 + bH, col);
        }
    }

    void stopExtraWindow() {
        m_extraWindowRunning = false;
        if (m_extraWindowHwnd) PostMessage(m_extraWindowHwnd, WM_CLOSE, 0, 0);
        if (m_extraWindowThread.joinable()) m_extraWindowThread.join();
        m_extraWindowHwnd = nullptr;
    }
#endif // LEPP_DJ_MODE_EXTRA_UI

    // =========================================================================
    // Member variables
    // =========================================================================

    // WASAPI
    IMMDevice*          m_pDevice        = nullptr;
    IAudioClient*       m_pAudioClient   = nullptr;
    IAudioCaptureClient*m_pCaptureClient = nullptr;
    HANDLE              m_hEvent         = nullptr;

    // Threading
    std::thread          m_captureThread;
    std::atomic<bool>    m_captureRunning{false};
    std::atomic<bool>    m_processActive{false};
    NoteCallback         m_noteCallback;

    // Audio params
    int   m_sampleRate   = 44100;
    int   m_bufferFrames = 512;

    // Ring buffer for FFT
    std::vector<float> m_ringBuf;
    int                m_ringHead = 0;
    bool               m_ringFull = false;

    // FFT
    float*         m_fftInput  = nullptr;
    fftwf_complex* m_fftOutput = nullptr;
    fftwf_plan     m_fftPlan   = nullptr;
    int            m_fftSize   = 4096;

    // Per-note state
    std::vector<float> m_noteEnergy;
    std::vector<bool>  m_noteActive;
    std::vector<int>   m_noteHold;      // minimum-hold countdown
    mutable std::mutex m_noteMutex;
    std::set<int>      m_currentActiveNotes;

    // Beat tracking
    std::vector<float> m_rmsHistory;
    std::atomic<float> m_estimatedBPM{120.0f};

    // Display data
    std::atomic<float>  m_currentRMS{0.0f};
    std::atomic<float>  m_currentPitch{0.0f};
    mutable std::mutex  m_magMutex;
    std::vector<float>  m_lastMagnitudes;
    mutable std::mutex  m_waveMutex;
    std::vector<float>  m_lastWaveform;

#ifdef LEPP_DJ_MODE_EXTRA_UI
    std::thread          m_extraWindowThread;
    HWND                 m_extraWindowHwnd = nullptr;
    std::atomic<bool>    m_extraWindowRunning{true};
#endif
};
