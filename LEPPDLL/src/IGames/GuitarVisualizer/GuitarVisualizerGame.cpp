// GuitarVisualizerGame.cpp
#include "GuitarVisualizerGame.h"
#include "GuitarStringEngine.h"
#include "GraphicsInformations.h"
#include "imgui.h"
#include <cmath>
#include <array>
#include <string>
#include <vector>

namespace {
// Standard tuning, low to high (string 0 = low E, matching
// GuitarFretboardInputHandler's own string-index convention) -- used only
// to LABEL the live frequency the engine reports, never to drive it.
constexpr std::array<double, 6> kOpenFreqHz = { 82.41, 110.00, 146.83, 196.00, 246.94, 329.63 };
constexpr std::array<const char*, 6> kOpenNoteName = { "E2", "A2", "D3", "G3", "B3", "E4" };
constexpr int kNumFrets = 12;

double fretFreq(int stringIdx, int fret) {
    return kOpenFreqHz[stringIdx] * std::pow(2.0, fret / 12.0);
}
} // namespace

// Pure display: reads GuitarStringEngine's IGraphicsInfo cache
// (graphicsStringStates()) every frame and draws it. Does NOT call
// noteOn()/noteOff() or otherwise trigger the engine -- notes come from
// whatever real input is actually plucking the strings (the keyboard
// fretboard, or anything else routed into GuitarStringEngine); this screen
// only ever reads, never writes.
class GuitarVisualizerGame::Panel : public ImGuiPanel {
public:
    Panel(GuitarVisualizerGame* owner) : m_owner(owner) {}

protected:
    void onFrame(ImGuiIO&, int W, int H) override {
        GuitarStringEngine* engine = m_owner->m_engine;

        std::vector<GuitarStringGraphicsState> states;
        if (engine) states = engine->graphicsStringStates();

        ImGui::TextColored(ImVec4(0.6f, 0.9f, 1.0f, 1.0f),
            "Guitar Visualizer -- read-only display of GuitarStringEngine's live IGraphicsInfo state.");
        ImGui::Separator();

        const float rowH = 46.0f;
        const float fretW = (W - 140.0f) / (kNumFrets + 1);
        const float startX = 130.0f;

        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImVec2 origin = ImGui::GetCursorScreenPos();

        for (int s = 0; s < 6; ++s) {
            float rowY = origin.y + s * rowH;

            bool engaged = false, active = false;
            double freqHz = 0.0;
            if (s < (int)states.size()) {
                engaged = states[s].engaged;
                active = states[s].active;
                freqHz = states[s].freqHz;
            }

            ImGui::SetCursorScreenPos(ImVec2(origin.x, rowY + 10));
            ImVec4 labelColor = active ? ImVec4(0.3f, 1.0f, 0.4f, 1.0f) : ImVec4(0.8f, 0.8f, 0.8f, 1.0f);
            ImGui::TextColored(labelColor, "%s %s", kOpenNoteName[s], engaged ? "*" : " ");

            // Each fret cell is drawn (never clickable) -- highlighted when
            // the live snapshot's freqHz is nearest to it, regardless of
            // what produced that pitch.
            for (int f = 0; f <= kNumFrets; ++f) {
                ImVec2 cellPos(startX + f * fretW, rowY);
                bool isNearestRinging = active && std::abs(freqHz - fretFreq(s, f)) < fretFreq(s, f) * 0.03;
                ImU32 col = isNearestRinging ? IM_COL32(60, 220, 90, 255) : IM_COL32(50, 50, 55, 255);
                draw->AddRectFilled(cellPos, ImVec2(cellPos.x + fretW - 2, cellPos.y + rowH - 4), col, 3.0f);
            }
        }

        ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + 6 * rowH + 10));
        if (!engine) {
            ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f),
                "No GuitarStringEngine attached -- select it as the IMUSICENGINE.");
        }
    }

private:
    GuitarVisualizerGame* m_owner;
};

GuitarVisualizerGame::GuitarVisualizerGame() = default;
GuitarVisualizerGame::~GuitarVisualizerGame() { shutdown(); }

bool GuitarVisualizerGame::init(const std::map<std::string, std::string>&) {
    return true;
}

void GuitarVisualizerGame::shutdown() {
    destroyScreen();
}

bool GuitarVisualizerGame::createScreen() {
    // graphicsStringStates() is a plain, always-live accessor now (see
    // GuitarStringEngine.h) -- no enable/disable to flip here. The engine
    // itself has zero edits for graphics purposes; the GRAPHICSINFO row's
    // on/off (gi::GraphicsInformationsWrapper) governs note-event taps for
    // OTHER visualizers (LEPPFGame), not this screen's direct string reads.
    m_panel = std::make_unique<Panel>(this);
    m_panel->start("Guitar Visualizer", 1000, 380);
    return true;
}

void GuitarVisualizerGame::destroyScreen() {
    if (m_panel) {
        m_panel->stop();
        m_panel.reset();
    }
}

void GuitarVisualizerGame::setActiveEngine(IMusicEngine* engine) {
    m_engine = dynamic_cast<GuitarStringEngine*>(gi::unwrap(engine));
}
