// FxUiDrums.inl -- the DRUMS pedal's face (included by FxUiMain.cpp, before drawPedal).
//
// A little LCD with a list: each drum of the kit is a row (its pixel drum, its name and note, the two knobs' positions, its steps),
// then [+] to add one, then the metronome's row (when CLICK is on). ^ v choose a row; the HITS / PATTERN / LEVEL knobs under the
// screen always work on the chosen row (they jump to its values when the choice moves). OK on [+]: pick a kind, then its note.
// OK on a drum: NOTE / KIND / REMOVE. CANCEL on the list: the kit menu (FREEZE KIT, LOAD KIT). < > on a row: the previous / next
// PATTERN. BPM, its CLICK lever, GRID and VOLUME are the whole kit's.
// Drawn in a 300 x 540 design space, scaled to the size the pedal has (the board shows it small, the zoom large).
// (DrumKitTables.h and <unordered_map> are included at the top of FxUiMain.cpp: this file lands inside its namespace)

namespace drumui {
float gS = 1.f;   // the pedal's scale while it draws

int pidx(const char* name) {   // the parameter's index (cached: the table never changes while the screen is open)
    static std::unordered_map<std::string, int> cache; static int seenCount = -1;
    if (seenCount != g->paramCount) { cache.clear(); seenCount = g->paramCount; }
    const auto it = cache.find(name); if (it != cache.end()) return it->second;
    const int i = findParam(name); cache[name] = i; return i;
}
int slotParam(int slot, const char* field) { char b[32]; std::snprintf(b, sizeof b, "drum%d_%s", slot + 1, field); return pidx(b); }
float val(int i, float dflt = 0.f) { return i >= 0 ? valueOf(i) : dflt; }
int ival(int i, int dflt = 0) { return i >= 0 ? (int)std::lround(valueOf(i)) : dflt; }

// ── Pixel drums: 16 x 12 sprites, one character per pixel ──
const char* const kKick[12] = { "....hhhhhhhh....", "..hhwwwwwwwwhh..", ".hwwwwwwwwwwwwh.", "hwwwwwwwwwwwwwwh", "hwwwwwrrrrwwwwwh", "hwwwwrrrrrrwwwwh",
                                "hwwwwwrrrrwwwwwh", "hwwwwwwwwwwwwwwh", ".hwwwwwwwwwwwwh.", "..hhwwwwwwwwhh..", "...lhhhhhhhhl...", "..l..........l.." };
const char* const kSnare[12] = { "................", "................", "..wwwwwwwwwwww..", ".hhhhhhhhhhhhhh.", ".ssmssssssmssss.", ".ssmssssssmssss.",
                                 ".ssmssssssmssss.", ".hhhhhhhhhhhhhh.", "......l..l......", ".....l....l.....", "....l......l....", "...l........l..." };
const char* const kTom[12] = { "................", "..wwwwwwwwwwww..", ".hhhhhhhhhhhhhh.", ".ssmssssssssmss.", ".ssmssssssssmss.", ".ssmssssssssmss.",
                               ".ssmssssssssmss.", ".ssmssssssssmss.", ".hhhhhhhhhhhhhh.", ".......ll.......", ".......ll.......", "................" };
const char* const kFloor[12] = { "..wwwwwwwwwwww..", ".hhhhhhhhhhhhhh.", ".ssmssssssssmss.", ".ssmssssssssmss.", ".ssmssssssssmss.", ".ssmssssssssmss.",
                                 ".ssmssssssssmss.", ".ssmssssssssmss.", ".hhhhhhhhhhhhhh.", "..l..........l..", "..l..........l..", ".l............l." };
const char* const kHatC[12] = { "................", "................", "................", ".......yy.......", "..yyyyyyyyyyyy..", "..yyyyyyyyyyyy..",
                                ".......ll.......", ".......ll.......", ".......ll.......", ".......ll.......", "......l..l......", ".....l....l....." };
const char* const kHatO[12] = { "................", ".......yy.......", "..yyyyyyyyyyyy..", "................", ".......ll.......", "..yyyyyyyyyyyy..",
                                ".......ll.......", ".......ll.......", ".......ll.......", ".......ll.......", "......l..l......", ".....l....l....." };
const char* const kCym[12] = { "................", "................", "......yyyy......", "..yyyyyyyyyyyy..", "yyyyyyyyyyyyyyyy", "................",
                               ".......ll.......", ".......ll.......", ".......ll.......", ".......ll.......", "......l..l......", ".....l....l....." };
const char* const kBell[12] = { "................", "......mmmm......", "......m..m......", ".....bbbbbb.....", ".....bbbbbb.....", "....bbbbbbbb....",
                                "....bbbbbbbb....", "...bbbbbbbbbb...", "...bbbbbbbbbb...", "..bbbbbbbbbbbb..", "..dddddddddddd..", "................" };
const char* const kClap[12] = { "................", "..pp........pp..", ".pppp......pppp.", ".pppp......pppp.", "..ppp......ppp..", "..pppp....pppp..",
                                "...pppp..pppp...", "....ppp..ppp....", "....ppp..ppp....", "....ppp..ppp....", "................", "................" };
const char* const kMetro[12] = { "................", ".......kk.......", "......kkkk......", "......k..k......", ".....k....k.....", ".....k....k.....",
                                 "....k......k....", "....k......k....", "...k........k...", "...kkkkkkkkkk...", "..dddddddddddd..", "................" };
const char* const kPlus[12] = { "................", "................", "................", ".......cc.......", ".......cc.......", "....cccccccc....",
                                "....cccccccc....", ".......cc.......", ".......cc.......", "................", "................", "................" };

// The sprite of a kind (-1 = the metronome, -2 = [+]), drawn into `box` with whole pixels; `hit` 0..1 makes it jump and flash.
void sprite(int kind, Rectangle box, float hit, Color ink) {
    using namespace drumkit;
    const char* const* rows = kind == -1 ? kMetro : kind == -2 ? kPlus : kind == Kick ? kKick : (kind == Snare || kind == Rimshot || kind == SideStick) ? kSnare
                            : (kind == TomHigh || kind == TomMid) ? kTom : kind == TomFloor ? kFloor : (kind == HatClosed || kind == HatPedal) ? kHatC
                            : kind == HatOpen ? kHatO : (kind == Crash || kind == Ride || kind == RideBell) ? kCym : kind == Cowbell ? kBell : kClap;
    const float px = std::max(1.f, std::floor(std::min(box.width / 16.f, box.height / 12.f) * 2.f) * 0.5f);
    const float ox = box.x + (box.width - 16 * px) * 0.5f, oy = box.y + (box.height - 12 * px) * 0.5f;
    const float t = (float)GetTime();
    const Color shell = (kind == Snare || kind == Rimshot || kind == SideStick) ? rgb(170, 182, 204) : rgb(178, 44, 44);
    const float flash = std::clamp(hit, 0.f, 1.f);
    for (int y = 0; y < 12; ++y) {
        // what moves on a hit: a cymbal wobbles (its rows slide, opposite ways), a head jumps a pixel, the hands meet
        float dx = 0.f, dy = 0.f;
        const bool metal = kind == HatClosed || kind == HatPedal || kind == HatOpen || kind == Crash || kind == Ride || kind == RideBell;
        if (metal && y < 6) dx = std::round(std::sin(t * 38.f + y) * flash * 1.6f) * px;
        if (!metal && kind >= 0 && kind != Clap && y < 9) dy = -std::round(flash * 1.4f) * px;
        for (int x = 0; x < 16; ++x) {
            const char ch = rows[y][x]; if (ch == '.') continue;
            Color c;
            switch (ch) {
                case 'h': c = rgb(196, 196, 206); break; case 'w': c = rgb(236, 230, 214); break; case 'r': c = rgb(206, 44, 40); break;
                case 's': c = shell; break; case 'm': c = rgb(214, 214, 222); break; case 'l': c = rgb(130, 132, 142); break;
                case 'y': c = rgb(222, 178, 60); break; case 'b': c = rgb(150, 150, 162); break; case 'd': c = rgb(64, 64, 72); break;
                case 'p': c = rgb(232, 186, 150); break; case 'k': c = rgb(196, 150, 96); break; default: c = ink; break;
            }
            if (flash > 0.02f && ch != 'l' && ch != 'd') c = mix(c, WHITE, flash * 0.55f);
            float sx = dx;
            if (kind == Clap) sx += (x < 8 ? 1.f : -1.f) * std::round(flash * 2.f) * px;   // the hands come together
            DrawRectangleRec(Rectangle{ ox + x * px + sx, oy + y * px + dy, px, px }, c);
        }
    }
    if (kind == Rimshot || kind == SideStick) {   // the stick across the rim
        const Vector2 a{ ox + 2 * px, oy + (kind == Rimshot ? 0.5f : 2.5f) * px }, b{ ox + 13 * px, oy + 4 * px };
        DrawLineEx(a, b, px * 0.9f, rgb(214, 170, 110));
    }
    if (kind == -1) {   // the metronome's pendulum: it swings from side to side, one way each click
        const float sw = (g->drumStep >= 0 ? (g->drumStep % 2 ? 1.f : -1.f) : 0.f) * (0.5f + 0.5f * (1.f - flash));
        const Vector2 pivot{ ox + 8 * px, oy + 9 * px }, tip{ pivot.x + sw * 3.5f * px, oy + 1.5f * px };
        DrawLineEx(pivot, tip, px * 0.8f, rgb(230, 230, 236));
        DrawRectangleRec(Rectangle{ tip.x - px, tip.y + 2 * px, 2 * px, px }, rgb(206, 44, 40));
    }
}

// A knob that clicks through whole positions: value = lo + position, position 0 .. count-1. Drag (finer for more positions), the wheel
// one at a time (Shift: 10), right-click back to 0. Drawn as the 3D knobs are; `shown` is the position it stands at.
void stepKnob(int pi, Vector2 c, float r, int lo, int count, int shown, const char* lab, const char* valueText, Color plate, bool dim, float unit = 1.f) {
    // the parameter holds (lo + position) * unit
    count = std::max(1, count); shown = std::clamp(shown, 0, count - 1);
    const bool live = pi >= 0 && !dim;
    const bool hov = live && hitCircle(c, r + 5);
    if (hov) gHot = pi;
    const auto put = [&](int pos) { send(pi, (float)(lo + std::clamp(pos, 0, count - 1)) * unit); };
    if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { gActive = pi; gLocal[pi] = (float)(lo + shown) * unit; gDragAccum = 0.f; }
    if (hov && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) put(0);
    const float wheel = hov ? GetMouseWheelMove() : 0.f;
    if (wheel != 0.f) put(shown + (wheel > 0 ? 1 : -1) * (IsKeyDown(KEY_LEFT_SHIFT) ? 10 : 1));
    if (gActive == pi) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            gDragAccum += -GetMouseDelta().y / gCam.zoom * (IsKeyDown(KEY_LEFT_SHIFT) ? 0.25f : 1.f);
            const float per = std::clamp(220.f / count, 1.2f, 16.f);   // pixels a position
            const int d = (int)(gDragAccum / per);
            if (d != 0) { gDragAccum -= d * per; put((int)std::lround(gLocal[pi] / unit) - lo + d); }
        } else gActive = -1;
    }
    const float t = count > 1 ? (float)shown / (count - 1) : 0.f;
    const Color ink = mix(plate, BLACK, 0.78f);
    const int ticks = count <= 17 ? count : 11;   // a tick a position when they are few
    for (int k = 0; k < ticks; ++k) {
        const float a = (135.f + 270.f * (ticks > 1 ? (float)k / (ticks - 1) : 0.f)) * DEG2RAD; const Vector2 d{ std::cos(a), std::sin(a) };
        DrawLineEx(Vector2{ c.x + d.x * (r + 3 * gS), c.y + d.y * (r + 3 * gS) }, Vector2{ c.x + d.x * (r + 7 * gS), c.y + d.y * (r + 7 * gS) }, 1.2f * std::max(0.6f, gS), ink);
    }
    const float h = std::max(2.f, r * 0.22f);
    cylinder3D(c, r, h, rgb(34, 34, 37), 0);
    const float a = (135.f + 270.f * t) * DEG2RAD; const Vector2 d{ std::cos(a), std::sin(a) };
    DrawLineEx(Vector2{ c.x + d.x * r * 0.68f, c.y + d.y * r * 0.68f }, Vector2{ c.x + d.x * (r - 1.5f), c.y + d.y * (r - 1.5f) }, std::max(1.5f, r * 0.11f), rgb(236, 232, 214));
    const Vector2 cc{ c.x, c.y - h * 0.5f };
    cylinder3D(cc, r * 0.6f, h * 1.1f, rgb(30, 30, 32), 14);
    DrawLineEx(Vector2{ cc.x + d.x * r * 0.12f, cc.y + d.y * r * 0.12f }, Vector2{ cc.x + d.x * r * 0.56f, cc.y + d.y * r * 0.56f }, std::max(1.4f, r * 0.09f), rgb(236, 232, 214));
    if (live && (gActive == pi || gHot == pi)) DrawRing(c, r + 1.f, r + 2.2f, 0, 360, 40, Fade(rgb(255, 210, 120), 0.6f));
    text(lab, c.x, c.y + r + 9 * gS, 11 * gS, ink);
    text(valueText, c.x, c.y - r - 19 * gS, 10 * gS, ink);
    if (dim) DrawCircleV(Vector2{ c.x, c.y + 2 * gS }, r + 10 * gS, Color{ plate.r, plate.g, plate.b, 160 });
}

} // namespace drumui

void drawDrumPedal(const Unit& u, Rectangle r, Color body) {
    using namespace drumkit; using namespace drumui;
    (void)u;
    const float s = std::min(r.width / 300.f, r.height / 540.f);
    const float ox = r.x + (r.width - 300.f * s) * 0.5f, oy = r.y + (r.height - 540.f * s) * 0.5f;
    const auto P = [&](float x, float y) { return Vector2{ ox + x * s, oy + y * s }; };
    const auto R = [&](float x, float y, float w, float h) { return Rectangle{ ox + x * s, oy + y * s, w * s, h * s }; };
    const int onP = pidx("drums_bypass"), bpmP = pidx("drums_bpm"), gridP = pidx("drums_grid"), volP = pidx("drums_level");
    const int clickP = pidx("drums_click"), cHitsP = pidx("drums_click_hits"), cPatP = pidx("drums_click_pat"), cLvlP = pidx("drums_click_level");
    if (onP < 0) return;
    gS = s;
    const bool on = val(onP) >= 0.5f, clickOn = val(clickP) >= 0.5f;
    const int grid = clampGrid(val(gridP, 4));
    const int playing = on ? g->drumStep : -1;

    // ── the enclosure ──
    DrawRectangleRounded(Rectangle{ r.x + 3, r.y + 5, r.width, r.height }, 0.06f, 8, rgb(0, 0, 0, 120));
    DrawRectangleRounded(r, 0.06f, 8, body);
    DrawRectangleRounded(Rectangle{ r.x + 4, r.y + 4, r.width - 8, r.height * 0.3f }, 0.1f, 8, Fade(WHITE, 0.07f));
    text("LEPP", P(22, 8).x, P(22, 8).y, 15 * s, rgb(230, 200, 120), -1);
    text("DRUMS", P(70, 10).x, P(70, 10).y, 12 * s, rgb(200, 200, 210), -1);
    // the row list: every drum in the kit, then [+] (while a slot is free), then the metronome (while CLICK is on)
    struct Ent { int type, slot; };   // type 0 drum, 1 [+], 2 metronome
    std::vector<Ent> ents; int freeSlot = -1;
    for (int k = 0; k < kSlots; ++k) { if (ival(slotParam(k, "kind")) > 0) ents.push_back({ 0, k }); else if (freeSlot < 0) freeSlot = k; }
    if (freeSlot >= 0) ents.push_back({ 1, freeSlot });
    if (clickOn) ents.push_back({ 2, -1 });

    static int sel = 0, top = 0, mode = 0, kindSel = Kick, note = 31, target = -1, menuSel = 0, choice = 0, kitSel = 0, kitTop = 0;
    static bool editing = false; static char kitName[40] = "";
    static int wantSlot = -1;
    // mode: 0 the list, 1 pick a kind, 2 set the note, 3 a drum's menu, 4 confirm REMOVE, 5 the kit menu, 6 name a kit, 7 load a kit
    if (const char* e = std::getenv("LEPP_FXUI_DRUMSEL")) { static bool once = false; if (!once) { once = true; sel = std::atoi(e); } }   // test hook
    if (wantSlot >= 0) for (int i = 0; i < (int)ents.size(); ++i) if (ents[(size_t)i].type == 0 && ents[(size_t)i].slot == wantSlot) { sel = i; wantSlot = -1; }
    sel = std::clamp(sel, 0, std::max(0, (int)ents.size() - 1));
    const Ent cur = ents.empty() ? Ent{ 1, 0 } : ents[(size_t)sel];

    if (r.width < 200.f) {   // ── on the board (small): just the kit playing, big enough to read; click the pedal to zoom and edit ──
        const Rectangle Lc{ r.x + 8, r.y + 26, r.width - 16, r.height - 70 };
        const Color lcd = rgb(14, 36, 30), ink = rgb(140, 245, 190), dim = rgb(70, 150, 112), red = rgb(255, 84, 70);
        DrawRectangleRec(Rectangle{ Lc.x - 3, Lc.y - 3, Lc.width + 6, Lc.height + 6 }, rgb(12, 14, 14));
        DrawRectangleRec(Lc, lcd);
        char hdr[32]; std::snprintf(hdr, sizeof hdr, "%d BPM  %d", ival(bpmP, 110), grid);
        text(hdr, Lc.x + 3, Lc.y + 2, 10, ink, -1);
        int rows = 0; for (const Ent& e : ents) rows += e.type != 1;
        const float rh = std::min(30.f, (Lc.height - 16) / std::max(1, rows));
        float y = Lc.y + 15;
        for (const Ent& e : ents) {
            if (e.type == 1) continue;
            const bool isClick = e.type == 2;
            const int kind = isClick ? -1 : ival(slotParam(e.slot, "kind"));
            const int hP = isClick ? cHitsP : slotParam(e.slot, "hits"), pP = isClick ? cPatP : slotParam(e.slot, "pat");
            const int hits = clampHits(val(hP), grid); const uint16_t m = mask(grid, hits, clampPattern(val(pP), grid, hits));
            sprite(kind, Rectangle{ Lc.x + 1, y, rh * 1.2f, rh - 2 }, on ? (isClick ? g->drumClickHit : g->drumHit[std::clamp(e.slot, 0, 7)]) : 0.f, ink);
            const float cx = Lc.x + rh * 1.3f + 2, cw = (Lc.x + Lc.width - 2 - cx) / grid;
            for (int st = 0; st < grid; ++st) {
                const Rectangle c{ cx + st * cw + 0.5f, y + rh * 0.2f, std::max(1.f, cw - 1), rh * 0.6f };
                const bool x = m >> st & 1u, now = st == playing;
                if (isClick) DrawRectangleRec(c, x ? red : Fade(rgb(210, 230, 220), 0.5f));
                else if (x) DrawRectangleRec(c, now ? WHITE : ink); else DrawRectangleLinesEx(c, 1.f, Fade(dim, 0.5f));
                if (now) DrawRectangleLinesEx(c, 1.f, WHITE);
            }
            y += rh;
        }
        if (rows == 0) text("empty: zoom to add", Lc.x + Lc.width * 0.5f, Lc.y + Lc.height * 0.45f, 10, dim);
        text("DRUMS", r.x + r.width * 0.5f, r.y + 6, 13, rgb(230, 200, 120));
        const Vector2 led{ r.x + r.width * 0.5f - 26, r.y + r.height - 20 }, fsw{ r.x + r.width * 0.5f + 6, r.y + r.height - 20 };
        if (on) DrawCircleGradient(led, 11, rgb(255, 30, 20, 120), rgb(255, 0, 0, 0));
        DrawCircleV(led, 4.f, on ? rgb(255, 50, 30) : rgb(70, 10, 10));
        stompSwitch(fsw, 1.f, rgb(46, 48, 56), hitCircle(fsw, 13), hitCircle(fsw, 13) && IsMouseButtonDown(MOUSE_BUTTON_LEFT));
        if (hitCircle(fsw, 13)) { gHot = onP; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(onP, on ? 0.f : 1.f); }
        return;
    }
    // ── the buttons (their presses drive the screen) ──
    const bool hov = hit(r), keys = !gNoInput && (hov || mode == 6);
    const float bs = 26.f; const Vector2 pc = P(62, 304);
    const auto padBtn = [&](Vector2 c, int dir) {
        const Rectangle b0{ c.x - bs * s * 0.5f, c.y - bs * s * 0.5f, bs * s, bs * s };
        const bool hot = hit(b0), down = hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT); if (hot) gUiHot = true;
        DrawRectangleRounded(Rectangle{ b0.x + 1, b0.y + 3 * s, b0.width, b0.height }, 0.3f, 6, rgb(0, 0, 0, 130));
        const Rectangle b{ b0.x, b0.y + (down ? 2.f * s : 0.f), b0.width, b0.height };
        DrawRectangleRounded(b, 0.3f, 6, hot ? rgb(74, 74, 84) : rgb(50, 50, 58));
        const float mx = b.x + b.width * 0.5f, my = b.y + b.height * 0.5f, a = b.width * 0.22f; const Color ac = rgb(220, 220, 228);
        if (dir == 0) DrawTriangle(Vector2{ mx, my - a }, Vector2{ mx - a, my + a * 0.7f }, Vector2{ mx + a, my + a * 0.7f }, ac);
        if (dir == 1) DrawTriangle(Vector2{ mx - a, my - a * 0.7f }, Vector2{ mx, my + a }, Vector2{ mx + a, my - a * 0.7f }, ac);
        if (dir == 2) DrawTriangle(Vector2{ mx - a, my }, Vector2{ mx + a * 0.7f, my + a }, Vector2{ mx + a * 0.7f, my - a }, ac);
        if (dir == 3) DrawTriangle(Vector2{ mx + a, my }, Vector2{ mx - a * 0.7f, my - a }, Vector2{ mx - a * 0.7f, my + a }, ac);
        return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT); };
    const bool typing = mode == 6;
    bool up = padBtn(Vector2{ pc.x, pc.y - bs * s }, 0) || (keys && !typing && IsKeyPressed(KEY_UP));
    bool dn = padBtn(Vector2{ pc.x, pc.y + bs * s }, 1) || (keys && !typing && IsKeyPressed(KEY_DOWN));
    bool lf = padBtn(Vector2{ pc.x - bs * s, pc.y }, 2) || (keys && !typing && IsKeyPressed(KEY_LEFT));
    bool rt = padBtn(Vector2{ pc.x + bs * s, pc.y }, 3) || (keys && !typing && IsKeyPressed(KEY_RIGHT));
    DrawRectangleRec(Rectangle{ pc.x - bs * s * 0.5f, pc.y - bs * s * 0.5f, bs * s, bs * s }, rgb(50, 50, 58));
    const auto roundBtn = [&](Vector2 c, float rr, const char* lab, Color col) {
        rr *= s; const bool hot = hitCircle(c, rr), down = hot && IsMouseButtonDown(MOUSE_BUTTON_LEFT); if (hot) gUiHot = true;
        DrawCircleV(Vector2{ c.x + 1, c.y + 3 * s }, rr, rgb(0, 0, 0, 130));
        const Vector2 b{ c.x, c.y + (down ? 2.f * s : 0.f) };
        DrawCircleV(b, rr, hot ? mix(col, WHITE, 0.15f) : col);
        DrawCircleGradient(Vector2{ b.x - rr * 0.3f, b.y - rr * 0.35f }, rr * 0.55f, Fade(WHITE, 0.25f), Fade(WHITE, 0.f));
        DrawRing(b, rr - 3 * s, rr, 0, 360, 32, Fade(BLACK, 0.25f));
        text(lab, c.x, c.y + rr + 3 * s, 10 * s, rgb(210, 210, 220));
        return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT); };
    // test hook: LEPP_FXUI_DRUMKEYS = "dn,ok,dn,..." presses the pedal's own buttons, one every 10 frames (u d l r ok can, or a letter to type)
    bool sUp = false, sDn = false, sLf = false, sRt = false, sOk = false, sCan = false;
    if (const char* e = std::getenv("LEPP_FXUI_DRUMKEYS")) {
        static std::vector<std::string> script; static bool parsed = false; static int fr = 0;
        if (!parsed) { parsed = true; std::string t; for (const char* q = e;; ++q) { if (*q == ',' || !*q) { if (!t.empty()) script.push_back(t); t.clear(); if (!*q) break; } else t += *q; } }
        ++fr;
        if (fr >= 20 && fr % 10 == 0 && (size_t)(fr / 10 - 2) < script.size()) {
            const std::string& k = script[(size_t)(fr / 10 - 2)];
            if (const char* lf2 = std::getenv("LEPP_FXUI_DRUMLOG")) { if (FILE* f = std::fopen(lf2, "a")) { std::fprintf(f, "fr %d key %s mode %d sel %d ents %d kindSel %d target %d note %d\n", fr, k.c_str(), mode, sel, (int)ents.size(), kindSel, target, note); std::fclose(f); } }
            sUp = k == "u"; sDn = k == "d"; sLf = k == "l"; sRt = k == "r"; sOk = k == "ok"; sCan = k == "can";
            if (k.size() == 1 && !sUp && !sDn && !sLf && !sRt) { const size_t len = std::strlen(kitName); if (len + 1 < sizeof kitName) { kitName[len] = k[0]; kitName[len + 1] = 0; } }
        }
    }
    const bool can = roundBtn(P(196, 308), 17, "CANCEL", rgb(80, 82, 96)) || (keys && IsKeyPressed(KEY_ESCAPE)) || (keys && !typing && IsKeyPressed(KEY_BACKSPACE)) || sCan;
    const bool ok = roundBtn(P(252, 298), 21, "OK", rgb(200, 120, 30)) || (keys && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))) || sOk;
    up = up || sUp; dn = dn || sDn; lf = lf || sLf; rt = rt || sRt;

    // ── what the buttons do ──
    const auto setSlot = [&](int slot, const char* f, float v) { const int i = slotParam(slot, f); if (i >= 0) send(i, v); };
    const int nEnt = (int)ents.size();
    if (mode == 0) {
        if (up && nEnt) sel = (sel + nEnt - 1) % nEnt;
        else if (dn && nEnt) sel = (sel + 1) % nEnt;
        else if ((lf || rt) && cur.type != 1) {   // the previous / next PATTERN of the row
            const int hP = cur.type == 2 ? cHitsP : slotParam(cur.slot, "hits"), pP = cur.type == 2 ? cPatP : slotParam(cur.slot, "pat");
            const int hits = clampHits(val(hP), grid), cnt = patternCount(grid, hits), p = clampPattern(val(pP), grid, hits);
            send(pP, (float)((p + (rt ? 1 : cnt - 1)) % cnt));
        }
        else if (ok && cur.type == 1) { target = cur.slot; editing = false; kindSel = Kick; mode = 1; }
        else if (ok && cur.type == 0) { target = cur.slot; menuSel = 0; mode = 3; }
        else if (can) { menuSel = 0; mode = 5; }
    } else if (mode == 1) {   // pick a kind
        if (up) kindSel = kindSel <= 1 ? kKinds - 1 : kindSel - 1;
        else if (dn) kindSel = kindSel >= kKinds - 1 ? 1 : kindSel + 1;
        else if (ok) {
            if (!editing) note = defaultNote(kindSel);
            setSlot(target, "kind", (float)kindSel); setSlot(target, "note", (float)note);
            if (!editing) setSlot(target, "hits", 0.f);   // silent until its note is set
            mode = 2;
        } else if (can) mode = editing ? 3 : 0;
    } else if (mode == 2) {   // set the note (it sounds at once, in the pattern)
        const int before = note;
        if (up) note = std::min(kNoteHi, note + 1); if (dn) note = std::max(kNoteLo, note - 1);
        if (rt) note = std::min(kNoteHi, note + 12); if (lf) note = std::max(kNoteLo, note - 12);
        if (note != before) setSlot(target, "note", (float)note);
        if (ok) {
            if (!editing) {   // a fresh drum starts with a part that suits it
                const int k = kindSel;
                const int hits = (k == HatClosed || k == HatPedal || k == Ride) ? grid : (k == Snare && grid >= 4) ? 2 : 1;
                setSlot(target, "hits", (float)hits); setSlot(target, "pat", k == Snare && grid >= 4 ? 1.f : 0.f); setSlot(target, "level", 1.f);
                wantSlot = target;   // the new drum's row is chosen (as soon as the host has it: its kind arrives a tick later)
            }
            mode = 0;
        } else if (can) {
            if (editing) mode = 3; else { setSlot(target, "kind", 0.f); mode = 1; }
        }
    } else if (mode == 3) {   // a drum's menu
        if (up) menuSel = (menuSel + 3) % 4; else if (dn) menuSel = (menuSel + 1) % 4;
        else if (ok) {
            editing = true; kindSel = std::max(1, ival(slotParam(target, "kind"))); note = ival(slotParam(target, "note"), 60);
            if (menuSel == 0) mode = 2; else if (menuSel == 1) mode = 1; else if (menuSel == 2) { choice = 0; mode = 4; } else mode = 0;
        } else if (can) mode = 0;
    } else if (mode == 4) {   // REMOVE: CANCEL is chosen first
        if (lf || rt || up || dn) choice ^= 1;
        if (can) mode = 3;
        else if (ok) { if (choice == 1) { setSlot(target, "kind", 0.f); setSlot(target, "hits", 0.f); setSlot(target, "pat", 0.f); } mode = 0; }
    } else if (mode == 5) {   // the kit menu
        if (up) menuSel = (menuSel + 2) % 3; else if (dn) menuSel = (menuSel + 1) % 3;
        else if (ok) {
            if (menuSel == 0) {   // FREEZE KIT: a name that is not taken yet
                for (int k = g->partCount[5] + 1;; ++k) {
                    std::snprintf(kitName, sizeof kitName, "KIT %d", k);
                    bool taken = false; for (int i = 0; i < g->partCount[5]; ++i) taken = taken || _stricmp(g->partList[5][i], kitName) == 0;
                    if (!taken) break;
                }
                mode = 6;
            } else if (menuSel == 1) { kitSel = 0; mode = 7; } else mode = 0;
        } else if (can) mode = 0;
    } else if (mode == 6) {   // typing the kit's name
        if (!gNoInput) {
            for (int ch = GetCharPressed(); ch > 0; ch = GetCharPressed()) { const size_t len = std::strlen(kitName); if (ch >= 32 && ch < 127 && len + 1 < sizeof kitName) { kitName[len] = (char)ch; kitName[len + 1] = 0; } }
            if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && kitName[0]) kitName[std::strlen(kitName) - 1] = 0;
        }
        strncpy_s(g->ampPresetName, sizeof(g->ampPresetName), kitName, _TRUNCATE);
        if (can) mode = 5;
        else if (ok && kitName[0]) { pushCmd(fxui::AmpPartStore, 5, 0); mode = 0; }
    } else if (mode == 7) {   // load a kit
        const int n = g->partCount[5];
        if (up && n) kitSel = (kitSel + n - 1) % n; else if (dn && n) kitSel = (kitSel + 1) % n;
        else if (ok && n) { pushCmd(fxui::AmpPartLoad, 5, kitSel); mode = 0; }
        else if (can) mode = 5;
    }

    // ── the screen ──
    const Rectangle bez = R(12, 30, 276, 236);
    DrawRectangleRounded(bez, 0.04f, 8, rgb(12, 14, 14));
    const Rectangle L = R(20, 38, 260, 220);
    const Color lcd = rgb(14, 36, 30), ink = rgb(140, 245, 190), dim = rgb(70, 150, 112), red = rgb(255, 84, 70);
    DrawRectangleRec(L, lcd); DrawRectangleLinesEx(L, 1, rgb(4, 16, 12));
    for (float yy = L.y; yy < L.y + L.height; yy += 2 * s) DrawLineEx(Vector2{ L.x, yy }, Vector2{ L.x + L.width, yy }, 0.5f, Fade(BLACK, 0.12f));   // the LCD's lines
    const float fs = s;   // print scales with the pedal
    {   char hdr[64]; std::snprintf(hdr, sizeof hdr, "%d BPM   GRID %d", ival(bpmP, 110), grid);
        text(hdr, L.x + 4 * s, L.y + 3 * s, 10 * fs, ink, -1);
        char st[24]; if (playing >= 0) std::snprintf(st, sizeof st, "STEP %d/%d", playing + 1, grid); else std::snprintf(st, sizeof st, on ? "" : "STOPPED");
        text(st, L.x + L.width - 4 * s, L.y + 3 * s, 10 * fs, on ? ink : dim, 1);
        DrawLineEx(Vector2{ L.x + 2, L.y + 16 * s }, Vector2{ L.x + L.width - 2, L.y + 16 * s }, 1.f, dim); }
    const float bodyY = L.y + 19 * s, rowH = 22.f * s, bodyH = L.height - 19 * s - 13 * s;
    const int vis = std::max(1, (int)(bodyH / rowH));
    const auto noteText = [](int n) { static char b[8]; noteName(n, b, sizeof b); return (const char*)b; };
    if (mode == 0) {
        if (sel < top) top = sel; if (sel >= top + vis) top = sel - vis + 1; top = std::clamp(top, 0, std::max(0, nEnt - vis));
        const float cellX = L.x + 104 * s, cellW = (L.x + L.width - 4 * s - cellX) / grid;
        for (int i = top; i < std::min(nEnt, top + vis); ++i) {
            const Ent& e = ents[(size_t)i]; const float y = bodyY + (i - top) * rowH; const bool chosen = i == sel;
            if (chosen) { DrawRectangleRec(Rectangle{ L.x + 1, y, L.width - 2, rowH - 1 }, Fade(ink, 0.16f)); DrawRectangleLinesEx(Rectangle{ L.x + 1, y, L.width - 2, rowH - 1 }, 1.f, ink); }
            const Rectangle spr{ L.x + 3 * s, y + 1 * s, 22 * s, rowH - 3 * s };
            if (e.type == 1) {
                sprite(-2, spr, 0.f, ink);
                text("ADD A DRUM", L.x + 30 * s, y + 5 * s, 9 * fs, chosen ? ink : dim, -1);
                continue;
            }
            const bool isClick = e.type == 2;
            const int kind = isClick ? -1 : ival(slotParam(e.slot, "kind"));
            const int hP = isClick ? cHitsP : slotParam(e.slot, "hits"), pP = isClick ? cPatP : slotParam(e.slot, "pat");
            const int hits = clampHits(val(hP), grid), cnt = patternCount(grid, hits), pat = clampPattern(val(pP), grid, hits);
            const uint16_t m = mask(grid, hits, pat);
            const float hitNow = isClick ? g->drumClickHit : g->drumHit[std::clamp(e.slot, 0, 7)];
            sprite(kind, spr, on ? hitNow : 0.f, ink);
            char nm[32]; if (isClick) std::snprintf(nm, sizeof nm, "CLICK"); else std::snprintf(nm, sizeof nm, "%s %s", kindName(kind), noteText(ival(slotParam(e.slot, "note"), 60)));
            text(nm, L.x + 29 * s, y + 1 * s, 9.5f * fs, chosen ? ink : mix(ink, dim, 0.3f), -1);
            char kp[32]; std::snprintf(kp, sizeof kp, isClick ? "ACC %d  P%d/%d" : "HITS %d  P%d/%d", hits, pat, cnt);   // the two knobs' positions
            text(kp, L.x + 29 * s, y + 11.5f * s, 8.5f * fs, isClick ? mix(red, dim, 0.3f) : dim, -1);
            // clicking a step on the screen turns it on/off: the new bar is found in the knob order, so HITS and PATTERN move to it
            static int cellFr = 0; int poke = -1;
            if (const char* e2 = std::getenv("LEPP_FXUI_DRUMCELL")) {   // test hook: "row:step,row:step,..." toggles one every 10 frames from frame 20
                if (i == top) ++cellFr;
                int n = 0, rr = -1, ss = -1; const char* q = e2; const int want = cellFr / 10 - 2;
                if (cellFr >= 20 && cellFr % 10 == 0) for (; *q; ++n) { if (std::sscanf(q, "%d:%d", &rr, &ss) == 2 && n == want && rr == i) poke = ss; const char* c2 = std::strchr(q, ','); if (!c2) break; q = c2 + 1; }
            }
            for (int st = 0; st < grid; ++st) {   // its bar: X filled; the metronome's accents red, its other clicks white
                const Rectangle c{ cellX + st * cellW + 1, y + 3 * s, std::max(1.f, cellW - 2), rowH - 7 * s };
                const Rectangle hitC{ cellX + st * cellW, y, cellW, rowH };
                if (poke == st || (hit(hitC) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))) {
                    gUiHot = true; sel = i;
                    const uint16_t nm2 = (uint16_t)(m ^ (1u << st)); int nh = 0; for (int b = 0; b < grid; ++b) nh += nm2 >> b & 1;
                    send(hP, (float)nh); send(pP, (float)indexOf(grid, nm2));
                }
                const bool x = m >> st & 1u, now = st == playing;
                Color fill = isClick ? (x ? red : rgb(210, 230, 220)) : ink;
                if (!isClick && !x) { DrawRectangleLinesEx(c, 1.f, Fade(dim, 0.6f)); }
                else DrawRectangleRec(c, now ? mix(fill, WHITE, 0.6f) : Fade(fill, isClick && !x ? 0.55f : 0.9f));
                if (now) DrawRectangleLinesEx(Rectangle{ c.x - 1, c.y - 1, c.width + 2, c.height + 2 }, 1.f, WHITE);
            }
        }
        if (nEnt > vis) { const float h = bodyH * vis / nEnt, y0 = bodyY + bodyH * top / nEnt; DrawRectangleRec(Rectangle{ L.x + L.width - 3, y0, 2, h }, dim); }
    } else if (mode == 1) {
        text(editing ? "CHANGE TO:" : "ADD:", L.x + 6 * s, bodyY + 2 * s, 10 * fs, dim, -1);
        const int visK = std::max(1, (int)((bodyH - 14 * s) / (13 * s)));
        static int kTop = 1; if (kindSel < kTop) kTop = kindSel; if (kindSel >= kTop + visK) kTop = kindSel - visK + 1;
        for (int k = kTop; k < std::min((int)kKinds, kTop + visK); ++k) {
            const float y = bodyY + 14 * s + (k - kTop) * 13 * s; const bool on2 = k == kindSel;
            if (on2) DrawRectangleRec(Rectangle{ L.x + 2, y - 1, L.width * 0.55f, 13 * s }, ink);
            text(kindName(k), L.x + 8 * s, y, 10 * fs, on2 ? lcd : ink, -1);
        }
        sprite(kindSel, Rectangle{ L.x + L.width * 0.6f, bodyY + 20 * s, L.width * 0.36f, L.width * 0.27f }, 0.f, ink);
    } else if (mode == 2) {
        text(kindName(kindSel), L.x + L.width * 0.5f, bodyY + 2 * s, 12 * fs, ink);
        sprite(kindSel, Rectangle{ L.x + L.width * 0.3f, bodyY + 20 * s, L.width * 0.4f, L.width * 0.3f }, 0.f, ink);
        char b[48]; std::snprintf(b, sizeof b, "NOTE  %s   %.0f Hz", noteText(note), 440.0 * std::pow(2.0, (note - 69) / 12.0));
        text(b, L.x + L.width * 0.5f, bodyY + 104 * s, 13 * fs, ink);
        text("^ v  a semitone    < >  an octave", L.x + L.width * 0.5f, bodyY + 124 * s, 9 * fs, dim);
    } else if (mode == 3 || mode == 5) {
        static const char* const dm[4] = { "NOTE", "KIND", "REMOVE", "BACK" };
        static const char* const km[3] = { "FREEZE KIT", "LOAD KIT", "BACK" };
        const int n = mode == 3 ? 4 : 3;
        if (mode == 3) { char t[48]; std::snprintf(t, sizeof t, "%s %s", kindName(ival(slotParam(target, "kind"))), noteText(ival(slotParam(target, "note"), 60))); text(t, L.x + 6 * s, bodyY + 2 * s, 10 * fs, dim, -1);
                         sprite(ival(slotParam(target, "kind")), Rectangle{ L.x + L.width * 0.62f, bodyY + 20 * s, L.width * 0.34f, L.width * 0.25f }, 0.f, ink); }
        else text("THE KIT", L.x + 6 * s, bodyY + 2 * s, 10 * fs, dim, -1);
        for (int i = 0; i < n; ++i) {
            const float y = bodyY + 18 * s + i * 16 * s; const bool on2 = i == menuSel;
            if (on2) DrawRectangleRec(Rectangle{ L.x + 2, y - 1, L.width * 0.55f, 15 * s }, ink);
            text(mode == 3 ? dm[i] : km[i], L.x + 8 * s, y, 11 * fs, on2 ? lcd : ink, -1);
        }
    } else if (mode == 4) {
        char q[48]; std::snprintf(q, sizeof q, "REMOVE %s ?", kindName(ival(slotParam(target, "kind"))));
        text(q, L.x + L.width * 0.5f, bodyY + 20 * s, 12 * fs, red);
        for (int k = 0; k < 2; ++k) {
            const Rectangle b{ L.x + L.width * (k ? 0.56f : 0.14f), bodyY + 50 * s, L.width * 0.3f, 18 * s };
            if (choice == k) DrawRectangleRec(b, k ? red : ink); else DrawRectangleLinesEx(b, 1, dim);
            text(k ? "CONFIRM" : "CANCEL", b.x + b.width * 0.5f, b.y + 3 * s, 11 * fs, choice == k ? lcd : ink);
        }
    } else if (mode == 6) {
        text("FREEZE THE KIT AS:", L.x + 8 * s, bodyY + 4 * s, 11 * fs, dim, -1);
        const Rectangle f{ L.x + 8 * s, bodyY + 22 * s, L.width - 16 * s, 20 * s };
        DrawRectangleRec(f, rgb(8, 24, 20)); DrawRectangleLinesEx(f, 1, ink);
        char shown[48]; std::snprintf(shown, sizeof shown, "%s%s", kitName, std::fmod(GetTime(), 1.0) < 0.5 ? "_" : ""); text(shown, f.x + 6 * s, f.y + 4 * s, 12 * fs, ink, -1);
        text("type a name   OK store   CANCEL back", L.x + L.width * 0.5f, bodyY + 50 * s, 9 * fs, dim);
    } else if (mode == 7) {
        const int n = g->partCount[5];
        text("LOAD A KIT:", L.x + 6 * s, bodyY + 2 * s, 10 * fs, dim, -1);
        if (n == 0) text("no kits yet: FREEZE one first", L.x + L.width * 0.5f, bodyY + 30 * s, 10 * fs, dim);
        const int visK = std::max(1, (int)((bodyH - 14 * s) / (14 * s)));
        if (kitSel < kitTop) kitTop = kitSel; if (kitSel >= kitTop + visK) kitTop = kitSel - visK + 1;
        for (int i = kitTop; i < std::min(n, kitTop + visK); ++i) {
            const float y = bodyY + 16 * s + (i - kitTop) * 14 * s; const bool on2 = i == kitSel;
            if (on2) DrawRectangleRec(Rectangle{ L.x + 2, y - 1, L.width - 4, 14 * s }, ink);
            text(g->partList[5][i], L.x + 8 * s, y, 11 * fs, on2 ? lcd : ink, -1);
        }
    }
    {   // the bottom line: what happened last, else what the buttons do here
        const char* hint = mode == 0 ? (cur.type == 1 ? "^ v  rows    OK  add a drum    CANCEL  kit" : "^ v  rows   < >  pattern   OK  edit   CANCEL  kit")
                         : mode == 1 ? "^ v  kind    OK  next    CANCEL  back" : mode == 2 ? "OK  done    CANCEL  back"
                         : mode == 4 ? "< >  choose    OK  do it" : mode == 6 ? "" : "^ v  choose    OK    CANCEL  back";
        static int seenSeq = 0; static double shownAt = -10.0;
        if (g->presetSeq != seenSeq) { seenSeq = g->presetSeq; shownAt = GetTime(); }
        const bool fresh = g->presetStatus[0] && GetTime() - shownAt < 4.0 && std::strstr(g->presetStatus, "KIT");
        text(fresh ? g->presetStatus : hint, L.x + L.width * 0.5f, L.y + L.height - 11 * s, 8 * fs, fresh ? ink : dim);
    }

    // ── the knobs: the kit's (BPM, its CLICK lever, GRID, VOLUME), then the chosen row's (HITS, PATTERN, LEVEL) ──
    char vb[32];
    const int bpm = std::clamp(ival(bpmP, 110), 20, 300);
    std::snprintf(vb, sizeof vb, "%d", bpm);
    stepKnob(bpmP, P(48, 392), 19 * s, 20, 281, bpm - 20, "BPM", vb, body, false);
    {   // the CLICK lever (the metronome): a chrome bat on a nut, up = on, and its lamp; drawn to the pedal's scale
        const Vector2 c = P(106, 388); const bool cOn = clickOn;
        const Rectangle area{ c.x - 16 * s, c.y - 22 * s, 32 * s, 44 * s };
        if (hit(area)) { gHot = clickP; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(clickP, cOn ? 0.f : 1.f); }
        softShadow(c, 9 * s, 2 * s);
        DrawPoly(c, 6, 9.5f * s, 0, rgb(120, 120, 126)); DrawPoly(Vector2{ c.x - 0.6f * s, c.y - 0.8f * s }, 6, 8.f * s, 0, rgb(200, 200, 206));
        DrawCircleGradient(c, 5.f * s, rgb(240, 240, 245), rgb(110, 110, 118));
        const Vector2 tip{ c.x + 1.2f * s, c.y + (cOn ? -1.f : 1.f) * 16.f * s };
        for (int k = 0; k < 5; ++k) DrawLineEx(c, tip, (5.f - k * 0.8f) * s, mix(rgb(110, 110, 118), rgb(250, 250, 252), k / 4.f));
        DrawCircleGradient(tip, 4.f * s, rgb(255, 255, 255), rgb(130, 130, 138));
        const Vector2 lamp{ c.x + 17 * s, c.y - 12 * s };
        if (cOn) { DrawCircleGradient(lamp, 12 * s, rgb(255, 40, 20, 110), rgb(255, 0, 0, 0)); DrawCircleGradient(lamp, 4.5f * s, rgb(255, 150, 120), rgb(220, 30, 20)); }
        else DrawCircleGradient(lamp, 4.5f * s, rgb(140, 30, 26), rgb(60, 6, 6));
        text("CLICK", c.x, c.y + 24 * s, 11 * s, mix(body, BLACK, 0.78f)); }
    std::snprintf(vb, sizeof vb, "%d", grid);
    stepKnob(gridP, P(170, 392), 19 * s, 1, 16, grid - 1, "GRID", vb, body, false);
    {   const float v = val(volP, 1.f); std::snprintf(vb, sizeof vb, "%.0f%%", v * 100.f);   // VOLUME in 5% steps (0 .. 200%)
        stepKnob(volP, P(246, 392), 19 * s, 0, 41, std::clamp((int)std::lround(v * 20.f), 0, 40), "VOLUME", vb, body, false, 0.05f); }
    // the chosen row's two knobs and its level: a drum's, or the metronome's accents (nothing for [+])
    const bool rowDrum = mode == 0 && cur.type == 0, rowClick = mode == 0 && cur.type == 2, none = !rowDrum && !rowClick;
    const int hP = rowClick ? cHitsP : rowDrum ? slotParam(cur.slot, "hits") : -1, pP = rowClick ? cPatP : rowDrum ? slotParam(cur.slot, "pat") : -1;
    const int lP = rowClick ? cLvlP : rowDrum ? slotParam(cur.slot, "level") : -1;
    const int hits = hP >= 0 ? clampHits(val(hP), grid) : 0, cnt = hP >= 0 ? patternCount(grid, hits) : 1, pat = pP >= 0 ? clampPattern(val(pP), grid, hits) : 0;
    // six knobs a row: HITS, PATTERN, LEVEL, then the drum's own sound: DECAY (how long it rings), TONE (darker .. brighter), SNAP (the attack)
    std::snprintf(vb, sizeof vb, "%d", hits);
    stepKnob(hP, P(34, 472), 15 * s, 0, grid + 1, hits, rowClick ? "ACCENTS" : "HITS", none ? "" : vb, body, none);
    std::snprintf(vb, sizeof vb, "%d/%d", pat, cnt);
    stepKnob(pP, P(80, 472), 15 * s, 0, cnt, pat, "PATTERN", none ? "" : vb, body, none);
    {   const float v = lP >= 0 ? val(lP, 1.f) : 0.f; std::snprintf(vb, sizeof vb, "%.0f%%", v * 100.f);
        stepKnob(lP, P(126, 472), 15 * s, 0, 41, std::clamp((int)std::lround(v * 20.f), 0, 40), "LEVEL", none ? "" : vb, body, none, 0.05f); }
    {   const int dP = rowDrum ? slotParam(cur.slot, "decay") : -1, tP = rowDrum ? slotParam(cur.slot, "tone") : -1, sP = rowDrum ? slotParam(cur.slot, "snap") : -1;
        const bool off = !rowDrum;
        const float dv = dP >= 0 ? val(dP, 1.f) : 1.f, tv = tP >= 0 ? val(tP, 0.f) : 0.f, sv = sP >= 0 ? val(sP, 1.f) : 1.f;
        std::snprintf(vb, sizeof vb, "x%.2f", dv);
        stepKnob(dP, P(172, 472), 15 * s, 4, 77, std::clamp((int)std::lround(dv * 20.f) - 4, 0, 76), "DECAY", off ? "" : vb, body, off, 0.05f);
        std::snprintf(vb, sizeof vb, "%+.0f", tv * 100.f);
        stepKnob(tP, P(218, 472), 15 * s, -12, 25, std::clamp((int)std::lround(tv * 20.f) + 12, 0, 24), "TONE", off ? "" : vb, body, off, 0.05f);
        std::snprintf(vb, sizeof vb, "x%.1f", sv);
        stepKnob(sP, P(264, 472), 15 * s, 0, 31, std::clamp((int)std::lround(sv * 10.f), 0, 30), "SNAP", off ? "" : vb, body, off, 0.1f); }

    // ── the footswitch and its LED ──
    const Vector2 led = P(120, 522), fsw = P(160, 522);
    if (on) DrawCircleGradient(led, 11 * s, rgb(255, 30, 20, 120), rgb(255, 0, 0, 0));
    DrawCircleV(led, 4.f * s, on ? rgb(255, 50, 30) : rgb(70, 10, 10));
    stompSwitch(fsw, s, body, hitCircle(fsw, 13 * s), hitCircle(fsw, 13 * s) && IsMouseButtonDown(MOUSE_BUTTON_LEFT));
    if (hitCircle(fsw, 13 * s)) { gHot = onP; if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(onP, on ? 0.f : 1.f); }
}
