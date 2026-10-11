// GuitarScopePanel.h
// A self-spawned native oscilloscope window for the live guitar input. It reads
// the FRESHEST captured samples straight off LiveAudioBus via peekLatest() — a
// NON-consuming, lock-free tap — so it never touches the audio-forwarding path
// (audio has priority; the scope only looks). Same Win32Panel pattern as the amp
// / drum panels: its own thread + 60 fps GDI double-buffered paint, no ImGui/GL,
// DLL-safe.
//
// Zero added latency to audio: the scope lives on its own UI thread and only
// copies already-written samples for display; the capture->bus->amp chain is
// unchanged. The PAUSE button below just stops this window's own copy+redraw
// work (peace of mind on a loaded machine, and less GDI/CPU churn) — it does
// not and cannot affect the audio thread, which never talks to this class.
//
// Also hosts a real (YIN-based, deterministic) guitar tuner under the
// waveform: dominant frequency, nearest note + octave, and a cents needle,
// referenced to a selectable A4 pitch (440 Hz standard / 432 Hz "old school").
// Changing that reference does NOT change what note a given string is tuned
// to (drop D/C etc. are untouched) — it only shifts what counts as "in tune"
// for every note uniformly.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Win32Panel.h"
#include "LiveAudioBus.h"
#include "PitchDetector.h"
#include "ENGINES_PARAMS.h"
#include <vector>
#include <cmath>
#include <cstdio>

class GuitarScopePanel : public Win32Panel {
protected:
    static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

    void onPaint(HDC dc, int W, int H) override {
        if (W <= 2 || H <= 2) return;
        const bool down = m_lDown.load();
        const bool clicked = down && !m_prev;
        const int mx = m_mx.load(), my = m_my.load();
        auto inRect = [&](int x,int y,int w,int h){ return mx>=x&&mx<=x+w&&my>=y&&my<=y+h; };

        // ── Pause button ─────────────────────────────────────────────────────
        int pbX = W - 92, pbY = 4, pbW = 84, pbH = 22;
        fillRect(dc, pbX, pbY, pbX+pbW, pbY+pbH, m_paused ? RGB(70,40,20) : RGB(20,40,24));
        frameRect(dc, pbX, pbY, pbX+pbW, pbY+pbH, m_paused ? RGB(200,120,60) : RGB(0,160,90));
        text(dc, pbX+10, pbY+4, m_paused ? "RESUME" : "PAUSE", m_paused ? RGB(255,200,150) : RGB(160,255,190), 12, FW_BOLD);
        if (clicked && inRect(pbX, pbY, pbW, pbH)) m_paused = !m_paused;

        // ── Tune Around dropdown (A4 reference) ─────────────────────────────
        int taX = W - 210, taY = 4, taW = 110, taH = 22;
        fillRect(dc, taX, taY, taX+taW, taY+taH, RGB(20,28,50));
        frameRect(dc, taX, taY, taX+taW, taY+taH, RGB(0,140,200));
        char taBuf[32]; sprintf_s(taBuf, "A4 = %d Hz", m_tuneA4Idx == 0 ? 440 : 432);
        text(dc, taX+8, taY+4, taBuf, RGB(180,220,255), 12, FW_BOLD);
        if (clicked && inRect(taX, taY, taW, taH)) m_tuneA4Idx = (m_tuneA4Idx + 1) % 2;
        const float a4Hz = (m_tuneA4Idx == 0) ? 440.0f : 432.0f;

        const int waveH = std::max(60, (H - 96));
        const int mid = waveH / 2;

        // ── grid: centre line + quarter guides ──────────────────────────────
        for (int k = 0; k < 5; ++k) {
            int y = k * waveH / 4;
            COLORREF c = (k == 2) ? RGB(40, 55, 95) : RGB(22, 30, 52);
            HPEN p = CreatePen(PS_SOLID, 1, c); HPEN op = (HPEN)SelectObject(dc, p);
            MoveToEx(dc, 0, y, nullptr); LineTo(dc, W, y);
            SelectObject(dc, op); DeleteObject(p);
        }

        if (m_paused) {
            text(dc, W/2 - 60, mid - 8, "PAUSED", RGB(200,150,90), 15, FW_BOLD);
        } else {
            // ── grab the freshest input samples (window sized for pitch detection
            //    down to ~55 Hz, not just what fits the pixel width) ────────────
            int N = std::max(W, 4096); if (N > 8192) N = 8192;
            if ((int)m_buf.size() < N) m_buf.assign(N, 0.0f);
            LiveAudioBus::instance().peekLatest(m_buf.data(), (size_t)N);

            float peak = 0.0f, sq = 0.0f;
            for (int i = 0; i < N; ++i) { float s = m_buf[i]; float a = std::fabs(s); if (a > peak) peak = a; sq += s * s; }
            float rms = std::sqrt(sq / (float)N);
            const bool clip = peak > 0.99f;
            const bool live = LiveAudioBus::instance().isActive();

            // ── waveform polyline (draw from the last W samples only) ──────────
            COLORREF wave = !live ? RGB(70, 80, 100) : (clip ? RGB(255, 90, 90) : RGB(0, 220, 255));
            HPEN wp = CreatePen(PS_SOLID, 1, wave); HPEN owp = (HPEN)SelectObject(dc, wp);
            for (int x = 0; x < W; ++x) {
                int i = std::clamp(N - W + x, 0, N - 1);
                float s = clampf(m_buf[i], -1.0f, 1.0f);
                int y = mid - (int)(s * (float)(mid - 6));
                if (x == 0) MoveToEx(dc, x, y, nullptr); else LineTo(dc, x, y);
            }
            SelectObject(dc, owp); DeleteObject(wp);

            // ── peak-level bar (bottom of the wave area) ────────────────────────
            int barW = (int)(peak * (float)(W - 20));
            fillRect(dc, 10, waveH - 14, 10 + barW, waveH - 6, clip ? RGB(200, 40, 40) : RGB(0, 150, 120));
            frameRect(dc, 10, waveH - 14, W - 10, waveH - 6, RGB(40, 55, 95));

            // ── header readout ──────────────────────────────────────────────────
            char hdr[160];
            sprintf_s(hdr, "GUITAR IN  %s    peak %.3f   rms %.3f",
                      live ? "* LIVE" : "o idle", peak, rms);
            text(dc, 8, 6, hdr, live ? RGB(120, 235, 180) : RGB(150, 160, 180), 14, FW_BOLD);
            if (clip) text(dc, W - 300, 6, "CLIP", RGB(255, 90, 90), 14, FW_BOLD);

            // ── tuner: run YIN every few frames (cheap either way, but no need
            //    to burn cycles on a full O(tau*N) pass at 60 fps) ───────────────
            if (++m_tuneFrame >= 3) {
                m_tuneFrame = 0;
                float f;
                // require actual signal, not silence/noise floor, before trusting a pitch
                if (rms > 0.004f && m_pitch.detect(m_buf.data(), (size_t)N, (double)SAMPLE_RATE, f)) {
                    m_lastHz = f; m_haveNote = true;
                } else if (rms <= 0.004f) {
                    m_haveNote = false;
                }
            }
        }

        drawTuner(dc, W, waveH + 8, H - waveH - 12, a4Hz);
        m_prev = down;
    }

private:
    void drawTuner(HDC dc, int W, int y, int h, float a4Hz) {
        fillRect(dc, 0, y, W, y + h, RGB(6, 8, 16));
        frameRect(dc, 4, y + 2, W - 4, y + h - 2, RGB(40, 55, 95));

        if (!m_haveNote) {
            text(dc, 16, y + h/2 - 8, "TUNER: play a note...", RGB(110, 120, 150), 14, FW_BOLD);
            return;
        }

        std::string name; int octave; float cents;
        freqToNote(m_lastHz, a4Hz, name, octave, cents);

        char big[32]; sprintf_s(big, "%s%d", name.c_str(), octave);
        text(dc, 16, y + 4, big, RGB(120, 235, 255), 26, FW_BOLD, "Georgia");

        char freqBuf[32]; sprintf_s(freqBuf, "%.2f Hz", m_lastHz);
        text(dc, 110, y + 10, freqBuf, RGB(160, 190, 220), 13);

        // cents needle: -50..+50, green near 0, red at the extremes
        int barX = 16, barY = y + h - 22, barW = W - 32, barH = 12;
        fillRect(dc, barX, barY, barX+barW, barY+barH, RGB(20, 24, 40));
        frameRect(dc, barX, barY, barX+barW, barY+barH, RGB(50, 65, 100));
        int midX = barX + barW/2;
        HPEN cp = CreatePen(PS_SOLID, 1, RGB(70, 90, 130)); HPEN ocp = (HPEN)SelectObject(dc, cp);
        MoveToEx(dc, midX, barY, nullptr); LineTo(dc, midX, barY+barH);
        SelectObject(dc, ocp); DeleteObject(cp);

        float c = clampf(cents, -50.0f, 50.0f);
        int needleX = midX + (int)(c / 50.0f * (barW/2 - 4));
        float absC = std::fabs(cents);
        COLORREF needleColor = (absC < 5.0f) ? RGB(90, 230, 110) : (absC < 15.0f ? RGB(230, 210, 60) : RGB(235, 80, 70));
        fillRect(dc, needleX - 2, barY - 4, needleX + 2, barY + barH + 4, needleColor);

        char centsBuf[32]; sprintf_s(centsBuf, "%+.0f cents", cents);
        text(dc, barX, barY - 18, centsBuf, needleColor, 12, FW_BOLD);
        text(dc, barX + barW - 90, barY - 18,
             (absC < 5.0f) ? "IN TUNE" : (cents > 0 ? "SHARP - tune down" : "FLAT - tune up"),
             needleColor, 11, FW_BOLD);
    }

    std::vector<float> m_buf;
    bool  m_prev = false;
    bool  m_paused = false;
    int   m_tuneA4Idx = 0;      // 0 = 440 Hz, 1 = 432 Hz

    PitchDetector m_pitch;
    int   m_tuneFrame = 0;
    float m_lastHz = 0.f;
    bool  m_haveNote = false;
};
