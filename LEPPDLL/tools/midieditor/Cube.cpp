// Cube.cpp -- the 3D view. Each channel is a platform; time runs along it and pitch
// across it, and the stack of platforms makes the cube of the whole song. The legend beside
// it keeps three things apart for every channel: working on it, seeing it, hearing it.
// Clicking a platform chooses what you work on; nothing here mutes anything by itself.
#include "App.h"
#include "rlgl.h"
#include "raymath.h"
#include <algorithm>
#include <cmath>
#include <vector>

using namespace ui;
using namespace med;

namespace {
float yaw = 0.72f, pitchAng = 0.42f, dist = 46.0f, spread = 1.0f;
float yawGoal = 0.72f, pitchGoal = 0.42f, distGoal = 46.0f, openNow = 0.f, openGoal = 0.f;
Vector3 pan{ 0, 0, 0 };
bool orbiting = false, panning = false;
Vector2 lastMouse{};
Vector2 pressAt{};
double lastClickTime = 0; int lastClickLayer = -1;
uint64_t builtVersion = 0;
struct Q { float x0, x1, z0, z1; };
std::vector<std::vector<Q>> quads;
const float kW = 26.f, kD = 13.f;   // cube footprint
double songLen = 1.0, songFull = 1.0, rangeA = 0.0;
int builtFilter = -1;
int scrubDrag = 0;   // 1 new range, 2 start edge, 3 end edge
double scrubAnchor = 0.0;
int loP = 21, hiP = 108;
float legendScroll = 0;

void rebuild() {
    const Doc& d = G.doc;
    quads.assign(d.layers.size(), {});
    std::vector<const Note*> notes;
    d.collectPlayed(notes);
    songFull = 1.0; loP = 127; hiP = 0;
    for (const Note* n : notes) songFull = std::max(songFull, n->end());
    // With a time filter the cube holds only that stretch, stretched to its whole length.
    rangeA = G.filterOn ? G.filterA : 0.0;
    const double rangeB = G.filterOn ? G.filterB : songFull * 1.02;
    songLen = std::max(0.25, rangeB - rangeA);
    const auto inside = [&](const Note* n) { return n->start < rangeB && n->end() > rangeA; };
    for (const Note* n : notes) if (inside(n)) { loP = std::min<int>(loP, n->pitch); hiP = std::max<int>(hiP, n->pitch); }
    if (loP > hiP) { loP = 48; hiP = 84; }
    const float pz = kD / (float)(hiP - loP + 1);
    for (const Note* n : notes) {
        if (n->layer >= quads.size() || !inside(n)) continue;
        const float x0 = -kW * 0.5f + (float)((std::max(n->start, rangeA) - rangeA) / songLen) * kW, x1 = -kW * 0.5f + (float)((std::min(n->end(), rangeB) - rangeA) / songLen) * kW;
        const float z0 = kD * 0.5f - (n->pitch - loP + 1) * pz, z1 = z0 + pz * 0.9f;
        quads[n->layer].push_back({ x0, std::max(x1, x0 + 0.03f), z0, z1 });
    }
    builtVersion = G.version;
    builtFilter = (int)(G.filterOn) * 7 + (int)(G.filterA * 8) * 31 + (int)(G.filterB * 8) * 131;
}
// However many channels there are, together they stand about as tall as the cube is deep.
// "Focus" opens the stack around the channel being worked on.
float layerY(int i, int count) {
    float y = ((float)i - (count - 1) * 0.5f) * std::min(4.f, kD / std::max(1, count - 1)) * spread;
    const int a = G.activeLayer;
    if (i > a) y += openNow * 2.6f; else if (i < a) y -= openNow * 2.6f;
    return y;
}
void reveal(int i) { Layer& l = G.doc.layers[(size_t)i]; l.hidden = false; l.editing = true; }
std::string routeOf(const Layer& l) {
    std::string engine = "Main";
    for (int i = 0; G.link && i < G.link->routeCount; ++i) if (G.link->routes[i].group == l.group) engine = G.link->routes[i].engine;
    return engine + " ch " + std::to_string(l.channel + 1);
}
} // namespace

void drawCube(Rectangle whole) {
    Doc& d = G.doc;
    if (builtVersion != G.version || builtFilter != (int)(G.filterOn) * 7 + (int)(G.filterA * 8) * 31 + (int)(G.filterB * 8) * 131) rebuild();
    const int count = (int)d.layers.size();
    if (G.activeLayer >= count) G.activeLayer = std::max(0, count - 1);

    // The legend takes the place of labels in the air, which can only collide.
    const bool legend = !G.cubePickOnly && whole.width > 620.f;
    const float legendW = legend ? 330.f : 0.f;
    const Rectangle area{ whole.x, whole.y, whole.width - legendW, whole.height };
    DrawRectangleRec(area, rgb(16, 17, 20));

    // The camera eases to where it was asked to go.
    const float ease = 1.f - std::pow(0.001f, std::min(0.1f, GetFrameTime()));
    yaw += (yawGoal - yaw) * ease; pitchAng += (pitchGoal - pitchAng) * ease; dist += (distGoal - dist) * ease; openNow += (openGoal - openNow) * ease;
    Camera3D cam{};
    cam.target = pan;
    cam.position = Vector3{ pan.x + dist * std::cos(pitchAng) * std::sin(yaw), pan.y + dist * std::sin(pitchAng), pan.z + dist * std::cos(pitchAng) * std::cos(yaw) };
    cam.up = Vector3{ 0, 1, 0 }; cam.fovy = 40.f; cam.projection = CAMERA_PERSPECTIVE;
    const double aspect = area.width / std::max(1.f, area.height);
    const Matrix view = MatrixLookAt(cam.position, cam.target, cam.up), proj = MatrixPerspective(cam.fovy * DEG2RAD, aspect, 0.05, 1000.0);

    // Which platform is under the mouse, nearest first; hidden ones can still be picked.
    const Vector2 m = mouse();
    int hover = -1; Vector3 hitPoint{};
    Rectangle toolsR{ area.x + 8, area.y + 8, 330, 26 };
    const Rectangle scrubR{ area.x + 8, area.y + area.height - 42, area.width - 16, 34 };
    if (over(area) && !CheckCollisionPointRec(m, toolsR) && !CheckCollisionPointRec(m, scrubR)) {
        const float nx = 2.f * (m.x - area.x) / area.width - 1.f, ny = 1.f - 2.f * (m.y - area.y) / area.height;
        const Vector3 farP = Vector3Unproject(Vector3{ nx, ny, 1.f }, proj, view);
        const Ray ray{ cam.position, Vector3Normalize(Vector3Subtract(farP, cam.position)) };
        float best = 1e9f;
        for (int i = 0; i < count; ++i) {
            const float y = layerY(i, count);
            const BoundingBox box{ Vector3{ -kW * 0.5f - 0.2f, y - 0.08f, -kD * 0.5f - 0.2f }, Vector3{ kW * 0.5f + 0.2f, y + 0.08f, kD * 0.5f + 0.2f } };
            const RayCollision c = GetRayCollisionBox(ray, box);
            if (c.hit && c.distance < best) { best = c.distance; hover = i; hitPoint = c.point; }
        }
    }
    static int legendHover = -1;
    const int shownHover = legendHover >= 0 ? legendHover : hover;

    // Input: drag rotates, middle drag slides, wheel zooms.
    const bool writeTool = G.pencil || IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
    if (pressed(area) && !CheckCollisionPointRec(m, toolsR) && !CheckCollisionPointRec(m, scrubR)) { orbiting = true; lastMouse = m; pressAt = m; consumeClick(); }
    if (orbiting) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            yawGoal -= (m.x - lastMouse.x) * 0.008f;
            pitchGoal = std::clamp(pitchGoal + (m.y - lastMouse.y) * 0.006f, 0.03f, 1.53f);
            lastMouse = m;
        } else {
            orbiting = false;
            if (std::fabs(m.x - pressAt.x) + std::fabs(m.y - pressAt.y) < 5.f) {
                const bool add = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL) || IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
                const double now = GetTime();
                if (hover >= 0 && G.cubePickOnly) { G.activeLayer = hover; ++G.version; }
                else if (hover >= 0 && writeTool) {
                    // Writing on a platform: the note lands there, and that channel comes into view.
                    const double beatAt = rangeA + std::max(0.0, (hitPoint.x + kW * 0.5f) / kW * songLen);
                    const double start = G.gridBeats > 0 ? std::floor(beatAt / G.gridBeats) * G.gridBeats : beatAt;
                    const float pz = kD / (float)(hiP - loP + 1);
                    const int pitch = std::clamp(loP + (int)std::floor((kD * 0.5f - hitPoint.z) / pz), 0, 127);
                    snapshot();
                    G.activeLayer = hover; reveal(hover);
                    d.addNote(*d.playedLaneAt(start), pitch, hover, start, G.gridBeats > 0 ? G.gridBeats : 1.0);
                    changed();
                    previewNote(hover, pitch, true); previewNote(hover, pitch, false);
                    say("Note " + pitchText(pitch) + " written on " + d.layers[(size_t)hover].name);
                } else if (hover >= 0) {
                    if (now - lastClickTime < 0.32 && lastClickLayer == hover) G.mainView = App::Main::Timeline;   // double-click: go and work on it
                    lastClickTime = now; lastClickLayer = hover;
                    if (add) d.layers[(size_t)hover].editing = !d.layers[(size_t)hover].editing;
                    else for (int k = 0; k < count; ++k) d.layers[(size_t)k].editing = k == hover;
                    G.activeLayer = hover;
                    ++G.version;
                }
            }
        }
    }
    if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE) && over(area)) { panning = true; lastMouse = m; }
    if (panning) {
        if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
            const Vector3 fw = Vector3Normalize(Vector3Subtract(cam.target, cam.position));
            const Vector3 right = Vector3Normalize(Vector3CrossProduct(fw, cam.up)), up = Vector3CrossProduct(right, fw);
            const float k = dist * 0.0016f;
            pan = Vector3Add(pan, Vector3Add(Vector3Scale(right, -(m.x - lastMouse.x) * k), Vector3Scale(up, (m.y - lastMouse.y) * k)));
            lastMouse = m;
        } else panning = false;
    }
    if (over(area)) {
        const float w = GetMouseWheelMove();
        if (w != 0.f) {
            if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) spread = std::clamp(spread + w * 0.12f, 0.2f, 5.f);
            else distGoal = std::clamp(distGoal * (w > 0 ? 0.9f : 1.1f), 6.f, 160.f);
        }
    }
    if (pressed(area, MOUSE_BUTTON_RIGHT) && hover >= 0) { openMenu(layerMenu(hover), m.x, m.y); consumeClick(); }

    // Draw
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
    rlViewport((int)area.x, GetScreenHeight() - (int)(area.y + area.height), (int)area.width, (int)area.height);
    rlDrawRenderBatchActive();
    rlMatrixMode(RL_PROJECTION); rlPushMatrix(); rlLoadIdentity();
    const double top = 0.05 * std::tan(cam.fovy * 0.5 * DEG2RAD);
    rlFrustum(-top * aspect, top * aspect, -top, top, 0.05, 1000.0);
    rlMatrixMode(RL_MODELVIEW); rlLoadIdentity();
    rlMultMatrixf(MatrixToFloat(view));
    rlEnableDepthTest();

    const double play = d.secToBeat(G.player.positionSec());
    const float playX = -kW * 0.5f + (float)((play - rangeA) / songLen) * kW;

    for (int i = 0; i < count; ++i) {
        const Layer& l = d.layers[(size_t)i];
        const float y = layerY(i, count);
        const Vector3 c{ 0, y, 0 };
        const Color col = fromU32(l.color);
        const bool audible = d.layerAudible(i);
        const bool picked = G.cubePickOnly ? G.activeLayer == i : l.editing;
        if (l.hidden) {   // out of sight: only its outline remains
            DrawCubeWiresV(c, Vector3{ kW, 0.04f, kD }, shownHover == i ? WHITE : alpha(col, 0.28f));
            continue;
        }
        const Color plate = picked ? mixc(rgb(26, 27, 32), col, 0.12f) : rgb(22, 23, 27);
        DrawCubeV(Vector3{ c.x, y - 0.06f, c.z }, Vector3{ kW + 0.3f, 0.1f, kD + 0.3f }, plate);
        const bool overlaps = G.cubePickOnly && G.mergeLayers.count(i) != 0;
        const Color edge = shownHover == i || i == G.activeLayer ? WHITE : overlaps ? rgb(226, 170, 80) : picked ? col : alpha(col, 0.45f);
        DrawCubeWiresV(Vector3{ c.x, y - 0.06f, c.z }, Vector3{ kW + 0.3f, 0.1f, kD + 0.3f }, edge);
        if (i < (int)quads.size()) {
            // Muted channels stay visible, drained of colour: seeing and hearing are separate.
            Color nc = picked ? col : mixc(col, rgb(90, 92, 100), 0.45f);
            if (!audible) nc = mixc(nc, rgb(60, 62, 68), 0.7f);
            const auto& qs = quads[(size_t)i];
            const float h = y + 0.02f;
            rlBegin(RL_QUADS);
            rlColor4ub(nc.r, nc.g, nc.b, 255);
            rlNormal3f(0, 1, 0);
            for (const Q& q : qs) {
                rlVertex3f(q.x0, h, q.z0); rlVertex3f(q.x0, h, q.z1); rlVertex3f(q.x1, h, q.z1); rlVertex3f(q.x1, h, q.z0);
            }
            rlEnd();
        }
    }
    // The playhead is a sheet through the whole stack.
    if (count > 0 && (play > 0 || G.player.playing()) && play >= rangeA && play <= rangeA + songLen) {
        const float h = layerY(count - 1, count) + 0.8f, b = layerY(0, count) - 0.8f;
        rlBegin(RL_QUADS);
        rlColor4ub(232, 76, 66, 70);
        rlVertex3f(playX, b, -kD * 0.5f); rlVertex3f(playX, b, kD * 0.5f); rlVertex3f(playX, h, kD * 0.5f); rlVertex3f(playX, h, -kD * 0.5f);
        rlVertex3f(playX, h, -kD * 0.5f); rlVertex3f(playX, h, kD * 0.5f); rlVertex3f(playX, b, kD * 0.5f); rlVertex3f(playX, b, -kD * 0.5f);
        rlEnd();
    }
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    rlMatrixMode(RL_PROJECTION); rlPopMatrix();
    rlMatrixMode(RL_MODELVIEW); rlLoadIdentity();
    rlViewport(0, 0, GetRenderWidth(), GetRenderHeight());
    EndScissorMode();

    const auto toScreen = [&](Vector3 p, Vector2& out) {
        Quaternion q{ p.x, p.y, p.z, 1.f };
        q = QuaternionTransform(q, view);
        q = QuaternionTransform(q, proj);
        if (q.w <= 0.001f) return false;
        out = Vector2{ area.x + (q.x / q.w + 1.f) * 0.5f * area.width, area.y + (1.f - q.y / q.w) * 0.5f * area.height };
        return true;
    };

    // Views
    {
        float x = toolsR.x;
        const auto tool = [&](const char* t, float w2, bool on, const char* tip) {
            const Rectangle r{ x, toolsR.y, w2, 26 };
            const bool c = button(r, t, on, T.accent, 12);
            hoverTip(r, tip);
            x += w2 + 4;
            return c;
        };
        if (tool("Reset", 50, false, "The whole cube, from the corner")) { yawGoal = 0.72f; pitchGoal = 0.42f; distGoal = 46.f; pan = Vector3{}; spread = 1.f; openGoal = 0.f; }
        if (tool("Top", 40, false, "From above")) pitchGoal = 1.53f;
        if (tool("Front", 48, false, "Time left to right, channels stacked")) { yawGoal = 0.f; pitchGoal = 0.05f; }
        if (tool("Side", 42, false, "Along the time")) { yawGoal = 1.5708f; pitchGoal = 0.05f; }
        if (tool("Focus", 50, openGoal > 0.5f, "Opens the stack around the channel you write on")) openGoal = openGoal > 0.5f ? 0.f : 1.f;
        if (tool("Write", 50, G.pencil, "Click a platform to write a note there. Alt+click does too.")) G.pencil = !G.pencil;
    }
    text("Drag rotate  \xC2\xB7  wheel zoom  \xC2\xB7  middle drag slide  \xC2\xB7  Shift+wheel spread", area.x + 12, area.y + area.height - 60, 12, T.faint);

    // The time filter: a map of the whole song. Drag to choose a stretch, or its edges to change it.
    {
        DrawRectangleRec(scrubR, rgb(22, 23, 27));
        const float bx0 = scrubR.x + 92, bw = scrubR.width - 92 - 70;
        const Rectangle bar{ bx0, scrubR.y + 3, bw, scrubR.height - 6 };
        text("Time filter", scrubR.x + 8, scrubR.y + 9, 12.5f, G.filterOn ? T.text : T.dim);
        const auto beatX = [&](double b2) { return bar.x + (float)(b2 / songFull) * bar.width; };
        const auto xBeat = [&](float x) { return std::clamp((double)(x - bar.x) / bar.width, 0.0, 1.0) * songFull; };
        // Bars as ticks, as many as can be told apart; a soft trace of where the music is dense.
        float lastX = -1e9f;
        for (size_t bi = 0; bi < d.bars().size(); ++bi) {
            const double st = d.bars()[bi].start;
            if (st > songFull) break;
            const float x = beatX(st);
            if (x - lastX < 42.f) continue;
            DrawLineEx(Vector2{ x, bar.y }, Vector2{ x, bar.y + bar.height }, 1.f, T.line);
            text(std::to_string(bi + 1), x + 3, bar.y + 1, 11, T.faint);
            lastX = x;
        }
        if (G.filterOn) {
            const float a = beatX(G.filterA), z = beatX(G.filterB);
            DrawRectangleRec(Rectangle{ a, bar.y, z - a, bar.height }, rgb(74, 136, 228, 90));
            DrawRectangleRec(Rectangle{ a - 1, bar.y, 3, bar.height }, T.blue);
            DrawRectangleRec(Rectangle{ z - 2, bar.y, 3, bar.height }, T.blue);
        }
        if (play <= songFull) { const float px = beatX(play); DrawLineEx(Vector2{ px, bar.y }, Vector2{ px, bar.y + bar.height }, 1.f, T.bad); }
        const auto snapBar = [&](double b2) { const Bar& k = d.bars()[(size_t)d.barAt(b2)]; return b2 - k.start < k.beats * 0.5 ? k.start : k.start + k.beats; };
        if (pressed(bar)) {
            consumeClick();
            const float a = G.filterOn ? beatX(G.filterA) : -1e9f, z = G.filterOn ? beatX(G.filterB) : -1e9f;
            if (std::fabs(m.x - a) < 6.f) { scrubDrag = 2; }
            else if (std::fabs(m.x - z) < 6.f) { scrubDrag = 3; }
            else { scrubDrag = 1; scrubAnchor = snapBar(xBeat(m.x)); }
        }
        if (scrubDrag) {
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                const double b2 = snapBar(xBeat(m.x));
                if (scrubDrag == 1) { if (std::fabs(b2 - scrubAnchor) > 1e-6) { G.filterOn = true; G.filterA = std::min(b2, scrubAnchor); G.filterB = std::max(b2, scrubAnchor); } }
                else if (scrubDrag == 2) { if (b2 < G.filterB - 1e-6) G.filterA = b2; }
                else if (b2 > G.filterA + 1e-6) G.filterB = b2;
            } else { scrubDrag = 0; G.dirty = true; }
        }
        if (button(Rectangle{ scrubR.x + scrubR.width - 64, scrubR.y + 5, 58, 24 }, "All", !G.filterOn, T.accent, 12)) G.filterOn = false;
        hoverTip(Rectangle{ scrubR.x + scrubR.width - 64, scrubR.y + 5, 58, 24 }, "The whole song");
    }
    // Where the mouse is on a platform.
    if (hover >= 0 && legendHover < 0) {
        const Layer& l = d.layers[(size_t)hover];
        const double beatAt = rangeA + std::max(0.0, (hitPoint.x + kW * 0.5f) / kW * songLen);
        const float pz = kD / (float)(hiP - loP + 1);
        const int pitch = std::clamp(loP + (int)std::floor((kD * 0.5f - hitPoint.z) / pz), 0, 127);
        tooltip(l.name + "\nbar " + std::to_string(d.barAt(beatAt) + 1) + "   " + pitchText(pitch) + "\n" + std::to_string(hover < (int)quads.size() ? quads[(size_t)hover].size() : 0) + " notes");
    }
    if (!legend) return;

    // ── Legend ───────────────────────────────────────────────────────────────
    const Rectangle lg{ area.x + area.width, whole.y, legendW, whole.height };
    DrawRectangleRec(lg, T.panel);
    DrawLineEx(Vector2{ lg.x, lg.y }, Vector2{ lg.x, lg.y + lg.height }, 1.f, T.line);
    int working = 0, visible = 0, hearing = 0;
    for (int i = 0; i < count; ++i) { const Layer& l = d.layers[(size_t)i]; if (l.editing) ++working; if (!l.hidden) ++visible; if (d.layerAudible(i)) ++hearing; }
    text(std::to_string(count) + " layers", lg.x + 12, lg.y + 7, 15, T.text, -1, true);
    char sum[80]; std::snprintf(sum, sizeof(sum), "%d working  \xC2\xB7  %d visible  \xC2\xB7  %d playing", working, visible, hearing);
    text(sum, lg.x + 12, lg.y + 27, 12, T.dim);
    // Column heads toggle the whole column.
    const float colW = 26, cx = lg.x + legendW - 14 - 3 * colW - 26;
    const auto head = [&](int col, const char* t, const char* tip, const std::function<void()>& act) {
        const Rectangle r{ cx + col * colW, lg.y + 44, colW - 2, 18 };
        text(t, r.x + r.width * 0.5f, r.y + 2, 11.5f, over(r) ? T.text : T.dim, 0, true);
        hoverTip(r, tip);
        if (pressed(r)) { act(); consumeClick(); }
    };
    head(0, "W", "Working on it: it can be edited. Click: all or none.", [&] { const bool all = working == count; for (Layer& l : d.layers) l.editing = !all; ++G.version; });
    head(1, "V", "Visible now. Click: all or none.", [&] { const bool all = visible == count; for (Layer& l : d.layers) l.hidden = all; ++G.version; });
    head(2, "P", "Plays when you hit Play. Click: all or none.", [&] { const bool all = hearing == count; for (Layer& l : d.layers) { l.solo = false; l.mute = all; } G.dirty = true; });
    const Rectangle list{ lg.x, lg.y + 64, legendW, lg.height - 64 };
    const float rowH = 40;
    scrollArea(list, legendScroll, rowH * (float)count + 4);
    legendHover = -1;
    const int selected = d.selectedCount();
    BeginScissorMode((int)list.x, (int)list.y, (int)list.width, (int)list.height);
    // Top of the stack first, as you see it.
    for (int row = 0; row < count; ++row) {
        const int i = count - 1 - row;
        Layer& l = d.layers[(size_t)i];
        const float y = list.y + row * rowH - legendScroll;
        if (y + rowH < list.y || y > list.y + list.height) continue;
        const Rectangle r{ lg.x, y, legendW, rowH - 1 };
        const bool rowHot = over(r) && over(list);
        if (rowHot) legendHover = i;
        DrawRectangleRec(r, i == G.activeLayer ? rgb(38, 44, 56) : rowHot ? T.panel2 : T.panel);
        const Color col = fromU32(l.color);
        DrawRectangleRec(Rectangle{ r.x, r.y + 3, 5, r.height - 6 }, l.hidden ? alpha(col, 0.3f) : col);
        const float textW = cx - r.x - 18;
        textFit(l.name, Rectangle{ r.x + 12, r.y + 3, textW, 18 }, 13, l.hidden ? T.faint : T.text, -1, i == G.activeLayer);
        textFit((l.drum ? std::string("Drums") : std::string(gmName(l.program))) + "  \xC2\xB7  " + routeOf(l), Rectangle{ r.x + 12, r.y + 20, textW, 16 }, 11.5f, T.faint);
        if (pressed(Rectangle{ r.x, r.y, cx - r.x - 2, r.height })) { G.activeLayer = i; if (openGoal > 0.5f) rebuild(); consumeClick(); }
        if (pressed(r, MOUSE_BUTTON_RIGHT)) { openMenu(layerMenu(i), mouse().x, mouse().y); consumeClick(); }
        const auto cell = [&](int c, const char* t, bool on, Color onC) { return iconToggle(Rectangle{ cx + c * colW, r.y + 10, colW - 3, 20 }, t, on, onC); };
        if (cell(0, "W", l.editing, T.accent)) { l.editing = !l.editing; ++G.version; }
        if (cell(1, "V", !l.hidden, T.accent)) { l.hidden = !l.hidden; ++G.version; }
        if (cell(2, "P", d.layerAudible(i), T.good)) { if (l.solo) l.solo = false; else l.mute = !l.mute; G.dirty = true; }
        // Selected notes can go straight there: the channel comes into view.
        const Rectangle send{ cx + 3 * colW + 1, r.y + 10, 24, 20 };
        if (selected > 0) {
            if (button(send, "\xE2\x86\x92", false, T.accent, 12)) { snapshot(); d.moveSelectedToLayer(i); G.activeLayer = i; changed(); say(std::to_string(selected) + " notes sent to " + l.name); }
            hoverTip(send, "Send the selected notes here");
        }
    }
    EndScissorMode();
    // A thin line ties the channel you point at to its platform.
    if (legendHover >= 0 && legendHover < count) {
        Vector2 p;
        const int row = count - 1 - legendHover;
        if (toScreen(Vector3{ kW * 0.5f, layerY(legendHover, count), kD * 0.5f }, p)) {
            const float ly = list.y + row * rowH - legendScroll + rowH * 0.5f;
            DrawLineEx(Vector2{ lg.x, ly }, p, 1.f, alpha(fromU32(d.layers[(size_t)legendHover].color), 0.8f));
            DrawCircleV(p, 3.f, fromU32(d.layers[(size_t)legendHover].color));
        }
    }
}
