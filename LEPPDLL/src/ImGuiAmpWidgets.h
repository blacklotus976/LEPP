// ImGuiAmpWidgets.h
// Skeuomorphic widget toolkit for the amp faceplate, built on Dear ImGui's
// ImDrawList (real per-primitive alpha/gradients/anti-aliasing — the whole
// reason this moved off plain GDI). Each widget is layered flat shapes
// (shadow, body, shading rings, specular highlight) rather than true
// per-pixel radial shaders — ImGui's draw list doesn't give you that
// cheaply, but layering reads convincingly as brushed metal / bakelite at
// UI sizes, which is the same trick real skeuomorphic plugin UIs use.
#pragma once
#include "imgui.h"
#include "imgui_internal.h"   // ImClamp
#include <cmath>
#include <cstdio>
#include <string>

namespace AmpUI {

inline ImU32 col(int r, int g, int b, int a = 255) { return IM_COL32(r, g, b, a); }

// ── Rotary knob: drag vertically to turn (standard pro-audio convention).
//    Hold Shift for fine adjustment. Returns true when value changes. ────────
inline bool Knob(const char* id, const char* label, float* value, float lo, float hi,
                  float radius = 24.0f, ImU32 accent = IM_COL32(230, 200, 120, 255)) {
    ImGuiIO& io = ImGui::GetIO();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float diameter = radius * 2.0f;
    ImVec2 center(pos.x + radius, pos.y + radius);

    ImGui::InvisibleButton(id, ImVec2(diameter, diameter + 30.0f));
    bool active  = ImGui::IsItemActive();
    bool hovered = ImGui::IsItemHovered();
    bool changed = false;
    if (active && io.MouseDelta.y != 0.0f) {
        float speed = (hi - lo) / 180.0f;
        if (io.KeyShift) speed *= 0.15f;
        float nv = ImClamp(*value - io.MouseDelta.y * speed, lo, hi);
        if (nv != *value) { *value = nv; changed = true; }
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    float t = (hi > lo) ? (*value - lo) / (hi - lo) : 0.0f;

    // shadow
    dl->AddCircleFilled(ImVec2(center.x + 2, center.y + 3), radius, col(0, 0, 0, 100), 40);
    // body: dark bakelite base + concentric shading rings (fake brushed metal)
    dl->AddCircleFilled(center, radius, col(26, 20, 16, 255), 40);
    for (int i = 0; i < 5; ++i) {
        float rr = radius * (0.90f - i * 0.15f);
        dl->AddCircle(center, rr, col(255, 255, 255, 8 + i * 3), 40, 1.0f);
    }
    // outer ring (brass/chrome)
    dl->AddCircle(center, radius, hovered ? col(255, 235, 190, 255) : accent, 40, active ? 3.0f : 2.0f);
    // specular highlight
    dl->AddEllipseFilled(ImVec2(center.x - radius * 0.32f, center.y - radius * 0.4f),
                          ImVec2(radius * 0.32f, radius * 0.18f), col(255, 255, 255, hovered ? 55 : 32), 0.0f, 20);

    // tick marks over a 270° sweep (225° start, clockwise)
    const float a0 = 225.0f * (3.14159265f / 180.0f);
    const float sweep = 270.0f * (3.14159265f / 180.0f);
    for (int i = 0; i <= 10; ++i) {
        float frac = i / 10.0f;
        float ang = a0 - frac * sweep;
        bool on = frac <= t + 1e-4f;
        float len = (i % 5 == 0) ? 6.0f : 3.5f;
        ImVec2 p0(center.x + std::cos(ang) * (radius - 1), center.y - std::sin(ang) * (radius - 1));
        ImVec2 p1(center.x + std::cos(ang) * (radius - 1 - len), center.y - std::sin(ang) * (radius - 1 - len));
        dl->AddLine(p0, p1, on ? accent : col(90, 78, 60, 200), on ? 2.0f : 1.0f);
    }
    // pointer
    float ang = a0 - t * sweep;
    ImVec2 tip(center.x + std::cos(ang) * (radius - 6), center.y - std::sin(ang) * (radius - 6));
    dl->AddLine(center, tip, col(250, 240, 220, 255), 2.2f);
    dl->AddCircleFilled(center, 2.2f, col(250, 240, 220, 255), 12);

    // label + value
    ImVec2 tp = ImGui::GetCursorScreenPos();
    if (label && *label) {
        ImVec2 ts = ImGui::CalcTextSize(label);
        dl->AddText(ImVec2(pos.x + radius - ts.x * 0.5f, pos.y + diameter + 2), col(210, 195, 160, 255), label);
    }
    char vb[32]; snprintf(vb, sizeof(vb), "%.2f", *value);
    ImVec2 vs = ImGui::CalcTextSize(vb);
    dl->AddText(ImVec2(pos.x + radius - vs.x * 0.5f, pos.y + diameter + 15), col(255, 225, 150, 255), vb);
    (void)tp;
    return changed;
}

// ── Toggle lever switch (real amp style, not a checkbox) ────────────────────
inline bool LeverSwitch(const char* id, const char* onLabel, const char* offLabel, bool* value,
                         ImVec2 size = ImVec2(56, 26)) {
    ImGui::PushID(id);
    ImGui::InvisibleButton("##lever", size);
    bool clicked = ImGui::IsItemClicked();
    bool hovered = ImGui::IsItemHovered();
    if (clicked) *value = !*value;

    ImVec2 p0 = ImGui::GetItemRectMin();
    ImVec2 p1 = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImU32 housing = col(20, 16, 12, 255);
    dl->AddRectFilled(p0, p1, housing, size.y * 0.5f);
    dl->AddRect(p0, p1, hovered ? col(255, 220, 150, 220) : col(120, 96, 60, 220), size.y * 0.5f, 0, 1.5f);

    float r = size.y * 0.5f - 3.0f;
    ImVec2 leverCenter = *value ? ImVec2(p1.x - size.y * 0.5f, (p0.y + p1.y) * 0.5f)
                                 : ImVec2(p0.x + size.y * 0.5f, (p0.y + p1.y) * 0.5f);
    ImU32 leverCol = *value ? col(90, 220, 120, 255) : col(200, 80, 70, 255);
    dl->AddCircleFilled(leverCenter, r, leverCol, 20);
    dl->AddCircle(leverCenter, r, col(20, 16, 12, 255), 20, 1.5f);

    const char* txt = *value ? onLabel : offLabel;
    ImVec2 ts = ImGui::CalcTextSize(txt);
    ImVec2 tpos((p0.x + p1.x) * 0.5f - ts.x * 0.5f, p1.y + 3);
    dl->AddText(tpos, col(210, 195, 160, 255), txt);

    ImGui::PopID();
    return clicked;
}

// ── Analog-style arc VU meter ────────────────────────────────────────────────
inline void VuMeter(const char* label, float peak01, ImVec2 size = ImVec2(90, 60)) {
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 center(p0.x + size.x * 0.5f, p0.y + size.y - 4.0f);
    float radius = size.x * 0.48f;

    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), col(10, 8, 6, 255), 6.0f);
    dl->AddRect(p0, ImVec2(p0.x + size.x, p0.y + size.y), col(120, 96, 60, 200), 6.0f, 0, 1.2f);

    const float a0 = 200.0f * (3.14159265f / 180.0f);
    const float sweep = 220.0f * (3.14159265f / 180.0f);
    int N = 24;
    for (int i = 0; i < N; ++i) {
        float f0 = (float)i / N, f1 = (float)(i + 1) / N;
        float ang0 = a0 - f0 * sweep, ang1 = a0 - f1 * sweep;
        ImU32 c = (f1 > 0.86f) ? col(230, 60, 50, 255) : (f1 > 0.65f ? col(230, 190, 60, 255) : col(70, 200, 110, 255));
        if (f0 > peak01) c = col(50, 45, 40, 255);
        dl->PathArcTo(center, radius, ang1, ang0, 8);
        dl->PathStroke(c, 0, 3.0f);
    }
    float needleAng = a0 - ImClamp(peak01, 0.0f, 1.0f) * sweep;
    ImVec2 tip(center.x + std::cos(needleAng) * (radius - 4), center.y - std::sin(needleAng) * (radius - 4));
    dl->AddLine(center, tip, col(240, 235, 220, 255), 2.0f);
    dl->AddCircleFilled(center, 2.5f, col(240, 235, 220, 255), 10);

    ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(p0.x + size.x * 0.5f - ts.x * 0.5f, p0.y + 2), col(200, 190, 160, 220), label);
    ImGui::Dummy(size);
}

// ── Glowing pilot/jewel light (power indicator) ──────────────────────────────
inline void PilotLight(bool lit, float radius = 6.0f, ImU32 litColor = IM_COL32(255, 70, 50, 255)) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 center(p.x + radius, p.y + radius);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (lit) {
        for (int i = 3; i >= 1; --i)
            dl->AddCircleFilled(center, radius * (1.0f + i * 0.6f), IM_COL32(255, 60, 40, 20), 24);
    }
    dl->AddCircleFilled(center, radius, lit ? litColor : IM_COL32(40, 20, 18, 255), 20);
    dl->AddCircle(center, radius, IM_COL32(20, 14, 10, 255), 20, 1.2f);
    dl->AddEllipseFilled(ImVec2(center.x - radius * 0.3f, center.y - radius * 0.3f),
                          ImVec2(radius * 0.3f, radius * 0.18f), IM_COL32(255, 255, 255, lit ? 160 : 40), 0.0f, 12);
    ImGui::Dummy(ImVec2(radius * 2, radius * 2));
}

// ── Small decorative speaker cone (grille cloth + cone + dust cap) ──────────
inline void SpeakerCone(float diameter = 90.0f) {
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float r = diameter * 0.5f;
    ImVec2 center(p0.x + r, p0.y + r);

    // basket rim
    dl->AddCircleFilled(center, r, IM_COL32(14, 10, 8, 255), 48);
    // cone shading rings (paper cone look)
    for (int i = 0; i < 6; ++i) {
        float rr = r * (0.86f - i * 0.12f);
        int shade = 40 + i * 10;
        dl->AddCircle(center, rr, IM_COL32(shade + 30, shade + 20, shade, 255), 48, 1.4f);
    }
    // dust cap
    dl->AddCircleFilled(center, r * 0.18f, IM_COL32(70, 62, 52, 255), 24);
    dl->AddCircle(center, r * 0.18f, IM_COL32(30, 24, 18, 255), 24, 1.0f);
    // grille cloth weave (sparse dot lattice over the outer 70%)
    int rings = 5;
    for (int ring = 2; ring <= rings; ++ring) {
        float rr = r * ((float)ring / (rings + 1)) * 0.95f;
        int dots = 10 + ring * 4;
        for (int d = 0; d < dots; ++d) {
            float ang = (2.0f * 3.14159265f) * d / dots + ring * 0.3f;
            ImVec2 dp(center.x + std::cos(ang) * rr, center.y + std::sin(ang) * rr);
            dl->AddCircleFilled(dp, 0.9f, IM_COL32(0, 0, 0, 60), 6);
        }
    }
    dl->AddCircle(center, r, IM_COL32(90, 72, 40, 255), 48, 1.5f);
    ImGui::Dummy(ImVec2(diameter, diameter));
}

// ── Selector cell: click to cycle through `count` labelled options ─────────
inline bool SelectorCell(const char* id, const char* prefix, int* value, int count,
                          const char* const* labels, ImVec2 size = ImVec2(118, 26)) {
    ImGui::PushID(id);
    ImGui::InvisibleButton("##sel", size);
    bool clicked = ImGui::IsItemClicked();
    bool hovered = ImGui::IsItemHovered();
    if (clicked) *value = (*value + 1) % count;

    ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, IM_COL32(30, 22, 14, 255), 5.0f);
    dl->AddRect(p0, p1, hovered ? IM_COL32(255, 220, 150, 220) : IM_COL32(130, 100, 60, 200), 5.0f, 0, 1.3f);
    char buf[64];
    int v = (*value >= 0 && *value < count) ? *value : 0;
    snprintf(buf, sizeof(buf), "%s: %s", prefix, labels[v]);
    dl->AddText(ImVec2(p0.x + 7, p0.y + 6), IM_COL32(255, 220, 165, 255), buf);
    ImGui::PopID();
    return clicked;
}

// ── ON/OFF toggle cell (compact rectangular variant of LeverSwitch) ────────
inline bool ToggleCell(const char* id, const char* label, float* boolFloat, ImVec2 size = ImVec2(118, 26)) {
    ImGui::PushID(id);
    ImGui::InvisibleButton("##tog", size);
    bool clicked = ImGui::IsItemClicked();
    bool on = *boolFloat > 0.5f;
    if (clicked) { on = !on; *boolFloat = on ? 1.0f : 0.0f; }

    ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, on ? IM_COL32(20, 48, 26, 255) : IM_COL32(46, 22, 18, 255), 5.0f);
    dl->AddRect(p0, p1, on ? IM_COL32(80, 220, 110, 220) : IM_COL32(190, 90, 80, 200), 5.0f, 0, 1.3f);
    char buf[64]; snprintf(buf, sizeof(buf), "%s: %s", label, on ? "ON" : "OFF");
    dl->AddText(ImVec2(p0.x + 7, p0.y + 6), on ? IM_COL32(180, 250, 195, 255) : IM_COL32(250, 195, 185, 255), buf);
    ImGui::PopID();
    return clicked;
}

// ── Section frame with a header, drawn as an inset metal-edged panel ────────
inline void BeginSection(const char* title, ImVec2 size, ImU32 bg = IM_COL32(46, 34, 20, 255)) {
    ImGui::PushID(title);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), bg, 8.0f);
    dl->AddRect(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(150, 118, 60, 255), 8.0f, 0, 1.5f);
    dl->AddText(ImVec2(p0.x + 10, p0.y + 6), IM_COL32(255, 210, 130, 255), title);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + 10, p0.y + 26));
    ImGui::BeginGroup();
}
inline void EndSection() {
    ImGui::EndGroup();
    ImGui::PopID();
}

} // namespace AmpUI
