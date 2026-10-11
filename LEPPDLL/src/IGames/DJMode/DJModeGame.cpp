#include "DJModeGame.h"
#include "SystemAudioCapture.h"
#include "imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>

// ───────────────────────── Panel ────────────────────────────────────────────
class DJModeGame::Panel : public ImGuiPanel {
public:
    explicit Panel(DJModeGame* owner) : m_owner(owner) {}

protected:
    void onFrame(ImGuiIO& io, int, int) override {
        DJModeGame& o = *m_owner;

        ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f),
                           "DJ MODE — LIVE SYSTEM AUDIO ANALYSIS");
        ImGui::TextDisabled("Captures whatever your PC is playing (Spotify, YouTube, any app) "
                            "and detects notes + chords in real time via WASAPI loopback.");
        ImGui::Separator();

        const bool running = o.m_capture && o.m_capture->isRunning();

        if (!running) {
            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.35f, 1.0f),
                               "Loopback capture is not running.");
            if (ImGui::Button("Start capture", ImVec2(140, 30))) {
                if (!o.m_capture) o.m_capture = std::make_unique<SystemAudioCapture>();
                DJModeGame* g = &o;
                o.m_capture->start(44100, 512,
                    [g](const std::string& noteName, bool isOn) {
                        // Note-offs are always forwarded so an engine never
                        // holds a stuck note; note-ons are gated on the
                        // route-to-engine toggle.
                        if (!g->m_noteSink) return;
                        if (isOn && !g->m_routeToEngine) return;
                        g->m_noteSink(noteName, isOn, isOn ? 0.85f : 0.0f, 0);
                    });
            }
            ImGui::SameLine();
            ImGui::TextDisabled("(This is what lets the app hear your speakers.)");
            return;
        }

        // ── Controls ─────────────────────────────────────────────────────
        bool prevRoute = o.m_routeToEngine;
        ImGui::Checkbox("Route detected notes to engine", &o.m_routeToEngine);
        if (prevRoute && !o.m_routeToEngine) {
            // Killed the route mid-note — send a note-off for everything the
            // engine currently has open, otherwise those notes hang forever.
            for (int m : o.m_capture->getActiveNotes()) {
                if (o.m_noteSink)
                    o.m_noteSink(SystemAudioCapture::midiToNoteName(m), false, 0.0f, 0);
            }
        }
        ImGui::SameLine();
        ImGui::TextDisabled(o.m_routeToEngine ? "(live-routing ON)"
                                              : "(visualizer only)");
        ImGui::SameLine();
        if (ImGui::Button("Stop capture")) o.m_capture->stop();
        ImGui::SameLine();
        ImGui::Text("SR %d  FFT %d  drops %llu",
                    o.m_capture->getSampleRate(), o.m_capture->getFFTSize(),
                    (unsigned long long)o.m_capture->getDropCount());
        ImGui::Separator();

        ImVec2 avail = ImGui::GetContentRegionAvail();

        // ── Waveform strip ───────────────────────────────────────────────
        ImGui::BeginChild("##wave", ImVec2(avail.x, 110), true);
        {
            std::vector<float> wave; o.m_capture->getWaveform(wave);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImVec2 sz = ImGui::GetContentRegionAvail();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), IM_COL32(5, 7, 18, 255));
            if (!wave.empty()) {
                float midY = p0.y + sz.y * 0.5f;
                float halfH = sz.y * 0.5f - 4.0f;
                int W = (int)sz.x;
                for (int x = 0; x < W; ++x) {
                    int i = (int)((float)x / W * wave.size());
                    if (i >= (int)wave.size()) break;
                    float s = std::clamp(wave[i], -1.0f, 1.0f);
                    float y = midY - s * halfH;
                    dl->AddLine(ImVec2(p0.x + x, midY), ImVec2(p0.x + x, y),
                                IM_COL32(0, 220, 255, 210));
                }
            }
        }
        ImGui::EndChild();

        // ── Spectrum ─────────────────────────────────────────────────────
        ImGui::BeginChild("##spec", ImVec2(avail.x, 150), true);
        {
            std::vector<float> mags; o.m_capture->getMagnitudes(mags);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImVec2 sz = ImGui::GetContentRegionAvail();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), IM_COL32(5, 7, 18, 255));
            if (!mags.empty()) {
                float maxMag = 1e-9f;
                for (float m : mags) if (m > maxMag) maxMag = m;
                const int bars = 64;
                float barW = sz.x / bars;
                float logMin = std::log10(20.0f), logMax = std::log10(20000.0f);
                for (int b = 0; b < bars; ++b) {
                    float lf0 = logMin + (float)b / bars * (logMax - logMin);
                    float lf1 = logMin + (float)(b + 1) / bars * (logMax - logMin);
                    int bin0 = (int)(std::pow(10.0f, lf0) * o.m_capture->getFFTSize() / o.m_capture->getSampleRate());
                    int bin1 = (int)(std::pow(10.0f, lf1) * o.m_capture->getFFTSize() / o.m_capture->getSampleRate());
                    bin0 = std::max(0, std::min((int)mags.size() - 1, bin0));
                    bin1 = std::max(bin0 + 1, std::min((int)mags.size(), bin1));
                    float peak = 0.0f;
                    for (int i = bin0; i < bin1; ++i) peak = std::max(peak, mags[i]);
                    float db = 20.0f * std::log10(peak / maxMag + 1e-10f);
                    float norm = std::max(0.0f, (db + 70.0f) / 70.0f);
                    float x0 = p0.x + b * barW;
                    float y0 = p0.y + sz.y - norm * sz.y;
                    int r = (int)(100 + 155 * norm);
                    int g = (int)(200 - 100 * norm);
                    int bl = 255 - (int)(200 * norm);
                    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + barW - 1, p0.y + sz.y),
                                      IM_COL32(r, g, bl, 255));
                }
            }
        }
        ImGui::EndChild();

        // ── Detection readout ────────────────────────────────────────────
        ImGui::BeginChild("##det", ImVec2(avail.x, 140), true);
        {
            ImGui::TextColored(ImVec4(0.4f, 1.0f, 0.7f, 1.0f), "DETECTED");
            ImGui::Separator();
            std::string dom = o.m_capture->getDominantNote();
            ImGui::Text("Dominant note (YIN): %s", dom.empty() ? "—" : dom.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("   %.2f Hz  |  RMS %.4f",
                                o.m_capture->getPitchHz(), o.m_capture->getRMS());

            auto activeN = o.m_capture->getActiveNotes();
            std::string nstr;
            for (int m : activeN) { if (!nstr.empty()) nstr += "  "; nstr += SystemAudioCapture::midiToNoteName(m); }
            ImGui::Text("Notes (%d):", (int)activeN.size());
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.6f, 1.0f, 0.8f, 1.0f), "%s", nstr.empty() ? "—" : nstr.c_str());

            auto chords = o.m_capture->getActiveChords();
            std::string cstr;
            for (auto& c : chords) { if (!cstr.empty()) cstr += "  "; cstr += c; }
            ImGui::Text("Chords (%d):", (int)chords.size());
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "%s", cstr.empty() ? "—" : cstr.c_str());

            if (o.m_routeToEngine && o.m_noteSink) {
                ImGui::TextDisabled("→ Routing every detected note to the current engine.");
            } else {
                ImGui::TextDisabled("→ Visualizer only (no notes are sent to the engine).");
            }
        }
        ImGui::EndChild();
    }

private:
    DJModeGame* m_owner;
};

// ───────────────────────── DJModeGame ───────────────────────────────────────
DJModeGame::DJModeGame() {}
DJModeGame::~DJModeGame() { shutdown(); }

bool DJModeGame::init(const std::map<std::string, std::string>&) { return true; }

void DJModeGame::shutdown() {
    if (m_capture) m_capture->stop();
    destroyScreen();
}

bool DJModeGame::createScreen() {
    if (!m_panel) m_panel = std::make_unique<Panel>(this);
    m_panel->start("DJ Mode", 900, 720);
    return true;
}

void DJModeGame::destroyScreen() {
    if (m_panel) m_panel->stop();
}