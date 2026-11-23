// FxUiInstruments.inl -- the instrument and input screens of lepp_fxui.exe.
// Included inside FxUiMain.cpp's anonymous namespace (it uses its widgets).
//
//   "guitar" GuitarStringEngine   : a whole electric guitar; strings really vibrate
//   "fret"   GuitarFretboardInput : the neck, big, to play and to rebuild the strings
//   "keys"   NativeKeyboardHook   : the computer keyboard + the piano it plays
//   "midi"   MIDI                 : a controller with the live keys, pedals, log
//   "drums"  DrumEngine           : a kit of pads
//   "scope"  IdentityForwardEngine: the live input
//   "panel"  anything else        : groups of knobs from the parameter table

void pushCmd(int kind, int a, int b, float f) {
    const int w = g->cmdWrite;
    g->cmds[(unsigned)w % fxui::kCmdSlots] = fxui::Cmd{ kind, a, b, f };
    std::atomic_thread_fence(std::memory_order_release);
    g->cmdWrite = w + 1;
}

std::string midiName(int n) {
    static const char* nn[] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
    if (n < 0 || n > 127) return "";
    return std::string(nn[n % 12]) + std::to_string(n / 12 - 1);
}
int midiOf(float hz) { return hz > 0 ? (int)std::lround(69.0 + 12.0 * std::log2(hz / 440.0)) : -1; }

Color kInk = rgb(226, 220, 205), kDim = rgb(140, 136, 126), kAccent = rgb(245, 170, 60), kLive = rgb(70, 225, 150);

bool pillButton(Rectangle r, const char* label, bool lit, Color litColor) {
    const bool hot = hit(r);
    DrawRectangleRounded(Rectangle{ r.x, r.y + 2, r.width, r.height }, 0.35f, 8, rgb(0, 0, 0, 130));
    DrawRectangleRounded(r, 0.35f, 8, lit ? litColor : hot ? rgb(66, 66, 72) : rgb(44, 44, 50));
    DrawRectangleRoundedLinesEx(r, 0.35f, 8, 1.f, lit ? mix(litColor, WHITE, 0.3f) : rgb(90, 90, 98));
    text(label, r.x + r.width * 0.5f, r.y + r.height * 0.5f - 8, 16, lit ? rgb(20, 18, 14) : kInk);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

void classicSwitch(float x, float y) {
    if (pillButton(Rectangle{ x, y, 138, 30 }, "Classic look")) g->switchRequest = g->switchRequest + 1;
}

// Filled polygon around a centre it can see every edge from.
void fillFan(const std::vector<Vector2>& pts, Vector2 c, Color col) {
    for (size_t i = 0; i < pts.size(); ++i) {
        const Vector2 a = pts[i], b = pts[(i + 1) % pts.size()];
        const float cross = (a.x - c.x) * (b.y - c.y) - (a.y - c.y) * (b.x - c.x);
        if (cross < 0) DrawTriangle(c, a, b, col); else DrawTriangle(c, b, a, col);
    }
}
std::vector<Vector2> smoothLoop(const std::vector<Vector2>& ctrl, int perSegment = 10) {
    std::vector<Vector2> out;
    const int n = (int)ctrl.size();
    for (int i = 0; i < n; ++i) {
        const Vector2 p0 = ctrl[(i + n - 1) % n], p1 = ctrl[i], p2 = ctrl[(i + 1) % n], p3 = ctrl[(i + 2) % n];
        for (int s = 0; s < perSegment; ++s)
            out.push_back(GetSplinePointCatmullRom(p0, p1, p2, p3, (float)s / perSegment));
    }
    return out;
}
void strokeLoop(const std::vector<Vector2>& pts, float w, Color c) {
    for (size_t i = 0; i < pts.size(); ++i) DrawLineEx(pts[i], pts[(i + 1) % pts.size()], w, c);
}

// A row of parameter groups as cards (knobs, switches, selectors, buttons).
void drawParamCards(Rectangle area, bool skipSpecial = true) {
    std::vector<std::string> groups;
    for (int i = 0; i < g->paramCount; ++i) {
        const std::string gr = g->params[i].group;
        if (std::find(groups.begin(), groups.end(), gr) == groups.end()) groups.push_back(gr);
    }
    (void)skipSpecial;
    const Color plate = rgb(206, 196, 170);
    int totalCells = 0;
    const int rowsPer = std::max(1, (int)(area.height / 165.f));
    std::vector<std::vector<int>> members;
    for (const std::string& gr : groups) {
        std::vector<int> m;
        for (int i = 0; i < g->paramCount; ++i) if (gr == g->params[i].group) m.push_back(i);
        totalCells += std::max(1, ((int)m.size() + rowsPer - 1) / rowsPer);
        members.push_back(m);
    }
    const float cell = std::min(118.f, (area.width - 14.f * (groups.size() + 1)) / std::max(1, totalCells));
    float x = area.x + 14;
    for (size_t k = 0; k < groups.size(); ++k) {
        const int cols = std::max(1, ((int)members[k].size() + rowsPer - 1) / rowsPer);
        const Rectangle card{ x, area.y, cols * cell, area.height };
        DrawRectangleRounded(Rectangle{ card.x + 2, card.y + 4, card.width, card.height }, 0.04f, 6, rgb(0, 0, 0, 120));
        DrawRectangleRounded(card, 0.04f, 6, plate);
        text(groups[k].c_str(), card.x + card.width * 0.5f, card.y + 10, 16, rgb(70, 50, 25));
        const float rowH = (card.height - 40) / rowsPer;
        for (size_t m = 0; m < members[k].size(); ++m) {
            const int i = members[k][m], col = (int)m % cols, row = (int)m / cols;
            const Vector2 c{ card.x + cell * (col + 0.5f), card.y + 40 + rowH * row + rowH * 0.42f };
            if (g->params[i].kind == (uint8_t)fxui::Kind::Button) {
                const Rectangle b{ c.x - cell * 0.44f, c.y - 16, cell * 0.88f, 32 };
                if (pillButton(b, g->params[i].label)) send(i, 1.f);
            } else control(i, c, plate, std::min(22.f, cell * 0.24f));
        }
        x += card.width + 14;
    }
}

// ── The MIDI player + looper: one module for every engine screen ───────────
// A slim strip along the bottom (file, time, a play button). Click it and a
// drawer opens over the screen: load, play, stop, loop, a seek bar, and the
// looper's A-B section to repeat a part. A .mid dropped on the window loads.
void fmtTime(char* out, size_t n, float s) { s = std::max(0.f, s); snprintf(out, n, "%d:%02d", (int)s / 60, (int)s % 60); }

void drawMidiDeck(Rectangle r) {
    static bool open = std::getenv("LEPP_DECK_OPEN") != nullptr;   // test hook: screenshots of the open drawer
    static bool testFile = false;
    if (!testFile) { testFile = true; if (const char* f = std::getenv("LEPP_DECK_FILE")) strncpy_s(g->deckDrop, sizeof(g->deckDrop), f, _TRUNCATE); }
    static int drag = 0;            // 1 seek, 2 loop start (A), 3 loop end (B)
    static float dragSec = 0.f;
    const bool have = g->deckNotes > 0;
    const float len = std::max(0.001f, g->deckLen);
    const Color green = rgb(90, 210, 120), dim = rgb(150, 152, 162), ink = rgb(200, 202, 210);

    // a .mid dropped anywhere on the window
    if (IsFileDropped()) {
        FilePathList f = LoadDroppedFiles();
        for (unsigned i = 0; i < f.count; ++i)
            if (IsFileExtension(f.paths[i], ".mid") || IsFileExtension(f.paths[i], ".midi")) { strncpy_s(g->deckDrop, sizeof(g->deckDrop), f.paths[i], _TRUNCATE); break; }
        UnloadDroppedFiles(f);
    }

    // ── the strip ──
    DrawRectangleRec(r, rgb(22, 23, 27));
    DrawRectangle((int)r.x, (int)r.y, (int)r.width, 1, rgb(70, 72, 80));
    if (have) DrawRectangleRec(Rectangle{ r.x, r.y, r.width * std::clamp(g->deckPos / len, 0.f, 1.f), 2 }, green);
    float x = r.x + 10;
    const float cy = r.y + r.height * 0.5f;
    const Rectangle chip{ x, r.y + 4, 74, r.height - 8 };
    const bool chipHot = hit(chip);
    DrawRectangleRounded(chip, 0.4f, 6, open ? rgb(60, 62, 70) : chipHot ? rgb(52, 54, 62) : rgb(38, 40, 46));
    text("MIDI", chip.x + 10, cy - 7, 14, ink, -1);
    if (!open) DrawTriangle({ chip.x + 56, cy + 3 }, { chip.x + 66, cy + 3 }, { chip.x + 61, cy - 3 }, ink);   // points up: the drawer opens upward
    else      DrawTriangle({ chip.x + 61, cy + 3 }, { chip.x + 66, cy - 3 }, { chip.x + 56, cy - 3 }, ink);   // points down: close
    x += 82;
    if (have) {   // the one control worth having closed: play / pause
        const Rectangle pb{ x, r.y + 4, 28, r.height - 8 };
        const bool hot = hit(pb);
        DrawRectangleRounded(pb, 0.4f, 6, g->deckPlaying ? green : hot ? rgb(60, 62, 70) : rgb(38, 40, 46));
        const Color c = g->deckPlaying ? rgb(20, 22, 20) : ink;
        if (g->deckPlaying) { DrawRectangle((int)pb.x + 9, (int)cy - 5, 3, 10, c); DrawRectangle((int)pb.x + 16, (int)cy - 5, 3, 10, c); }
        else DrawTriangle({ pb.x + 10, cy - 6 }, { pb.x + 10, cy + 6 }, { pb.x + 20, cy }, c);
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pushCmd(fxui::DeckPlay);
        x += 36;
    }
    char line[200], a[16], b[16];
    if (g->deckFile[0] == 0) snprintf(line, sizeof line, "click to load a MIDI file  -  or drop a .mid here");
    else if (!have) snprintf(line, sizeof line, "%s", g->deckFile);
    else { fmtTime(a, sizeof a, g->deckPos); fmtTime(b, sizeof b, g->deckLen);
           snprintf(line, sizeof line, "%s   %s / %s%s", g->deckFile, a, b, g->deckLoop ? "   LOOP" : ""); }
    BeginScissorMode((int)(x * gCam.zoom + gCam.offset.x), (int)(r.y * gCam.zoom + gCam.offset.y), (int)(std::max(10.f, r.x + r.width - x - 8) * gCam.zoom), (int)(r.height * gCam.zoom));
    text(line, x, cy - 7, 13, g->deckFile[0] ? dim : rgb(120, 122, 132), -1);
    EndScissorMode();
    // anywhere else on the strip opens / closes the drawer (nothing loaded yet: straight to the file picker)
    const Rectangle rest{ chip.x, r.y, r.width - 10, r.height };
    if (hit(rest) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !(have && x > chip.x + 82 && gMouse.x >= chip.x + 82 && gMouse.x < chip.x + 82 + 28)) {
        if (!have && !open && !chipHot) pushCmd(fxui::DeckLoad);
        else open = !open;
    }

    // ── the drawer ──
    const float DHt = 96.f;
    const Rectangle d{ r.x, r.y - DHt, r.width, DHt };
    gDeckShield = open ? d : Rectangle{};
    if (!open) { drag = 0; return; }
    DrawRectangleRec(Rectangle{ d.x, d.y - 6, d.width, 6 }, rgb(0, 0, 0, 70));   // a soft shadow over the screen
    DrawRectangleRec(d, rgb(30, 31, 37));
    DrawRectangle((int)d.x, (int)d.y, (int)d.width, 1, rgb(80, 82, 92));
    float bx = d.x + 14; const float by = d.y + 10, bh = 30;
    if (pillButton(Rectangle{ bx, by, 84, bh }, "LOAD")) pushCmd(fxui::DeckLoad);                                             bx += 92;
    if (pillButton(Rectangle{ bx, by, 84, bh }, g->deckPlaying ? "PAUSE" : "PLAY", g->deckPlaying, green) && have) pushCmd(fxui::DeckPlay); bx += 92;
    if (pillButton(Rectangle{ bx, by, 70, bh }, "STOP") && have) pushCmd(fxui::DeckStop);                                    bx += 78;
    if (pillButton(Rectangle{ bx, by, 70, bh }, "LOOP", g->deckLoop != 0)) pushCmd(fxui::DeckLoop);                          bx += 84;
    if (g->deckLoop && have) {   // the looper: mark a section from where it is playing
        if (pillButton(Rectangle{ bx, by, 64, bh }, "SET A")) pushCmd(fxui::DeckLoopA, 0, 0, std::min(g->deckPos, g->deckLoopB - 0.05f)); bx += 70;
        if (pillButton(Rectangle{ bx, by, 64, bh }, "SET B")) pushCmd(fxui::DeckLoopB, 0, 0, std::max(g->deckPos, g->deckLoopA + 0.05f)); bx += 70;
        if (pillButton(Rectangle{ bx, by, 76, bh }, "WHOLE")) { pushCmd(fxui::DeckLoopA, 0, 0, 0.f); pushCmd(fxui::DeckLoopB, 0, 0, 0.f); } bx += 84;
    }
    if (have) { fmtTime(a, sizeof a, drag == 1 ? dragSec : g->deckPos); fmtTime(b, sizeof b, g->deckLen); snprintf(line, sizeof line, "%s / %s   %d notes", a, b, g->deckNotes);
                text(line, d.x + d.width - 14, by + 7, 14, ink, 1); }

    // seek bar: click or drag; with the loop on, the A and B handles move the section
    const Rectangle bar{ d.x + 14, d.y + 58, d.width - 28, 12 };
    const auto secAt = [&](float mx) { return std::clamp((mx - bar.x) / bar.width, 0.f, 1.f) * len; };
    const auto xAt = [&](float s) { return bar.x + bar.width * std::clamp(s / len, 0.f, 1.f); };
    DrawRectangleRounded(bar, 0.5f, 6, rgb(48, 50, 58));
    if (!have) { text("load a file, then click the bar to jump anywhere in it", bar.x + bar.width * 0.5f, bar.y + 16, 12, rgb(110, 112, 122)); return; }
    const float ax = xAt(g->deckLoopA), bxp = xAt(g->deckLoopB);
    if (g->deckLoop) DrawRectangleRec(Rectangle{ ax, bar.y, bxp - ax, bar.height }, rgb(245, 170, 60, 70));
    const float shown = drag == 1 ? dragSec : g->deckPos;
    DrawRectangleRounded(Rectangle{ bar.x, bar.y, xAt(shown) - bar.x, bar.height }, 0.5f, 6, green);
    DrawCircleV(Vector2{ xAt(shown), bar.y + bar.height * 0.5f }, 8, rgb(230, 232, 240));
    if (g->deckLoop) for (int k = 0; k < 2; ++k) {   // the handles
        const float hx = k ? bxp : ax;
        DrawTriangle({ hx, bar.y + bar.height + 2 }, { hx + 7, bar.y + bar.height + 12 }, { hx - 7, bar.y + bar.height + 12 }, rgb(245, 170, 60));
        text(k ? "B" : "A", hx, bar.y + bar.height + 12, 11, rgb(245, 170, 60));
    }
    const bool down = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (drag == 0 && down) {
        const Rectangle grab{ bar.x - 8, bar.y - 8, bar.width + 16, bar.height + 32 };
        if (hit(grab)) {
            if (g->deckLoop && gMouse.y > bar.y + bar.height && std::fabs(gMouse.x - ax) < 12) drag = 2;
            else if (g->deckLoop && gMouse.y > bar.y + bar.height && std::fabs(gMouse.x - bxp) < 12) drag = 3;
            else drag = 1;
            dragSec = secAt(gMouse.x);
        }
    }
    if (drag) {
        dragSec = secAt(gMouse.x);
        if (drag == 2) DrawLineEx({ xAt(dragSec), bar.y - 4 }, { xAt(dragSec), bar.y + bar.height + 4 }, 2, rgb(245, 170, 60));
        if (drag == 3) DrawLineEx({ xAt(dragSec), bar.y - 4 }, { xAt(dragSec), bar.y + bar.height + 4 }, 2, rgb(245, 170, 60));
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {   // one command on release: no flood while dragging
            if (drag == 1) pushCmd(fxui::DeckSeek, 0, 0, dragSec);
            if (drag == 2) pushCmd(fxui::DeckLoopA, 0, 0, std::min(dragSec, g->deckLoopB - 0.05f));
            if (drag == 3) pushCmd(fxui::DeckLoopB, 0, 0, std::max(dragSec, g->deckLoopA + 0.05f));
            drag = 0;
        }
    }
}

// ── A horizontal piano ──────────────────────────────────────────────────────
bool isBlackKey(int n) { const int p = n % 12; return p == 1 || p == 3 || p == 6 || p == 8 || p == 10; }
int gPianoHeld = -1;
// Returns the note under the mouse (-1 none). levels: velocity per note.
int drawPiano(Rectangle r, int low, int high, const int32_t* levels, Color lit) {
    int whites = 0;
    for (int n = low; n <= high; ++n) if (!isBlackKey(n)) ++whites;
    const float w = r.width / whites;
    int under = -1;
    float x = r.x;
    std::vector<float> xOf((size_t)128, 0.f);
    for (int n = low; n <= high; ++n) {
        if (isBlackKey(n)) continue;
        const Rectangle k{ x, r.y, w - 1, r.height };
        const int lv = levels[n];
        const bool on = lv > 0;
        DrawRectangleGradientV((int)k.x, (int)k.y, (int)k.width, (int)k.height,
                               on ? mix(lit, WHITE, 0.45f) : rgb(250, 248, 240), on ? lit : rgb(214, 210, 198));
        DrawRectangleLinesEx(k, 1, rgb(60, 56, 50));
        if (hit(k)) under = n;
        if (n % 12 == 0 && w >= 14.f) text(midiName(n).c_str(), k.x + k.width * 0.5f, k.y + k.height - 18, 12, rgb(90, 84, 74));
        xOf[(size_t)n] = x;
        x += w;
    }
    x = r.x;
    for (int n = low; n <= high; ++n) {
        if (!isBlackKey(n)) { x += w; continue; }
        const Rectangle k{ x - w * 0.31f, r.y, w * 0.62f, r.height * 0.62f };
        const int lv = levels[n];
        DrawRectangleRec(Rectangle{ k.x + 2, k.y, k.width, k.height + 2 }, rgb(0, 0, 0, 120));
        DrawRectangleGradientV((int)k.x, (int)k.y, (int)k.width, (int)k.height, lv > 0 ? mix(lit, BLACK, 0.2f) : rgb(44, 42, 42), lv > 0 ? lit : rgb(10, 10, 10));
        if (hit(k)) under = n;
    }
    return under;
}

// ── The guitar ──────────────────────────────────────────────────────────────
const float kOpenHz[6] = { 82.41f, 110.f, 146.83f, 196.f, 246.94f, 329.63f };
int   gGtrHeldString = -1;
float gGtrStrumY = -1.f;

// Shapes are baked once, pixel by pixel, into textures: real gradients, wood grain
// and a lit edge bevel, which flat polygons cannot give.
float wobble(float x, float y) {   // smooth value noise
    const float ix = std::floor(x), iy = std::floor(y), fx = x - ix, fy = y - iy;
    auto h = [](float a, float b) { const float s = std::sin(a * 127.1f + b * 311.7f) * 43758.5453f; return s - std::floor(s); };
    const float u = fx * fx * (3 - 2 * fx), v = fy * fy * (3 - 2 * fy);
    return (h(ix, iy) * (1 - u) + h(ix + 1, iy) * u) * (1 - v) + (h(ix, iy + 1) * (1 - u) + h(ix + 1, iy + 1) * u) * v;
}
struct Baked { Texture2D tex{}; Vector2 pos{}; };
struct ShadeIn { float x, y, d, nx, ny; };   // pixel, distance inside the edge, outward normal
template <class F> Baked bakeShape(const std::vector<Vector2>& outline, F shade) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (const Vector2& p : outline) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
    x0 = std::floor(x0) - 1; y0 = std::floor(y0) - 1;
    const int W = (int)(x1 - x0) + 3, H = (int)(y1 - y0) + 3;
    std::vector<Color> px((size_t)W * H);
    const size_t n = outline.size();
    for (int j = 0; j < H; ++j) for (int i = 0; i < W; ++i) {
        const float x = x0 + i + 0.5f, y = y0 + j + 0.5f;
        bool inside = false; float best = 1e12f, bx = 0, by = 0;
        for (size_t k = 0; k < n; ++k) {
            const Vector2 a = outline[k], b = outline[(k + 1) % n];
            if ((a.y > y) != (b.y > y) && x < a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y)) inside = !inside;
            const float ex = b.x - a.x, ey = b.y - a.y, t = std::clamp(((x - a.x) * ex + (y - a.y) * ey) / std::max(1e-6f, ex * ex + ey * ey), 0.f, 1.f);
            const float qx = a.x + ex * t, qy = a.y + ey * t, dd = (x - qx) * (x - qx) + (y - qy) * (y - qy);
            if (dd < best) { best = dd; bx = qx; by = qy; }
        }
        const float dist = std::sqrt(best);
        const float alpha = std::clamp((inside ? dist : -dist) + 0.5f, 0.f, 1.f);
        if (alpha <= 0.f) { px[(size_t)j * W + i] = Color{ 0, 0, 0, 0 }; continue; }
        const float l = std::max(1e-3f, dist), sign = inside ? 1.f : -1.f;
        Color c = shade(ShadeIn{ x, y, inside ? dist : 0.f, sign * (bx - x) / l, sign * (by - y) / l });
        c.a = (unsigned char)(c.a * alpha);
        px[(size_t)j * W + i] = c;
    }
    Image img{ px.data(), W, H, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };
    Baked out; out.tex = LoadTextureFromImage(img); out.pos = Vector2{ x0, y0 };
    SetTextureFilter(out.tex, TEXTURE_FILTER_BILINEAR);
    return out;
}
Color lit(Color c, float amt) {   // amt > 0 toward white, < 0 toward black
    return amt > 0 ? mix(c, WHITE, std::min(amt, 1.f)) : mix(c, BLACK, std::min(-amt, 1.f));
}
// Light from the upper left; an edge rolling toward it brightens.
float bevel(const ShadeIn& s, float width, float strength) {
    if (s.d >= width) return 0.f;
    const float roll = 1.f - s.d / width;
    return (-s.nx * 0.5f - s.ny * 0.85f) * roll * roll * strength;
}

// The "guitar" screen (GuitarStringEngine) is the 3D headless Floyd: FxUiGuitar3D.inl.

void chromeRect(Rectangle r, float round) {
    DrawRectangleRounded(Rectangle{ r.x + 1, r.y + 2, r.width, r.height }, round, 6, rgb(0, 0, 0, 110));
    DrawRectangleRounded(r, round, 6, rgb(150, 152, 158));
    DrawRectangleRounded(Rectangle{ r.x + 1, r.y + 1, r.width - 2, r.height * 0.45f }, round, 6, rgb(232, 234, 238));
}
void woodDot(Vector2 c) { DrawCircleGradient(c, 2.2f, rgb(220, 220, 226), rgb(90, 90, 96)); }

// ── The fretboard input ─────────────────────────────────────────────────────
int gFretSelected = 0, gFretHeldStr = -1, gFretHeldFret = -1, gFretDrag = -1;
float gFretNew = 0.25f, gFretDragValue = 0.f;

bool hSlider(int id, Rectangle r, const char* label, const char* valueText, float t, float& outT) {
    text(label, r.x, r.y - 22, 16, kDim, -1);
    text(valueText, r.x + r.width, r.y - 22, 16, kInk, 1);
    DrawRectangleRounded(r, 0.5f, 6, rgb(20, 18, 16));
    DrawRectangleRounded(Rectangle{ r.x, r.y, r.width * t, r.height }, 0.5f, 6, mix(kAccent, BLACK, 0.2f));
    DrawCircleGradient(Vector2{ r.x + r.width * t, r.y + r.height * 0.5f }, 11, rgb(240, 240, 236), rgb(130, 130, 128));
    if (hit(Rectangle{ r.x - 8, r.y - 8, r.width + 16, r.height + 16 }) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) gFretDrag = id;
    if (gFretDrag == id) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { outT = std::clamp((gMouse.x - r.x) / r.width, 0.f, 1.f); return true; }
        gFretDrag = -1;
    }
    return false;
}

struct Cap { const char* label; int vk; float w; };
const std::vector<std::vector<Cap>>& keyRows();
bool gFretMapMode = false;
int gFretTab = 0;   // 0 play, 1 map keys, 2 tune
int gMapStr = -1, gMapFret = -1;        // what the next key goes to

// Map mode: the keyboard itself, showing what every key does.
void drawFretKeyMap(Rectangle ed) {
    DrawRectangleRounded(ed, 0.05f, 6, rgb(40, 36, 32));
    const bool armed = gMapStr >= 0;
    if (armed) {
        std::string what = "String " + std::to_string(gMapStr + 1) + (gMapFret < 0 ? " pick key" : std::string(" fret ") + g->strings[gMapStr].frets[gMapFret].note);
        what += ":  press a key, or click one below. Esc cancels.";
        text(what.c_str(), ed.x + 18, ed.y + 8, 17, kAccent, -1);
    } else text("Click a key-cap or a PICK pad above, then press the key you want for it.", ed.x + 18, ed.y + 8, 17, kInk, -1);
    const float unit = (ed.width - 190) / 15.f, rowH = 34;
    float y = ed.y + 32;
    for (const auto& row : keyRows()) {
        float x = ed.x + 14;
        for (const Cap& c : row) {
            std::string job; bool isString = false;
            for (int i = 0; i < g->stringCount; ++i) {
                if (g->strings[i].keyVk == c.vk) { job = "S" + std::to_string(i + 1); isString = true; }
                for (int f = 0; f < g->strings[i].fretCount; ++f)
                    if (g->strings[i].frets[f].vk == c.vk) job = g->strings[i].frets[f].note;
            }
            const Rectangle r{ x, y, unit * c.w - 3, rowH - 3 };
            const bool hot = hit(r);
            DrawRectangleRounded(r, 0.18f, 4, isString ? rgb(230, 170, 70) : !job.empty() ? rgb(232, 226, 210) : hot ? rgb(96, 94, 92) : rgb(70, 68, 66));
            text(c.label, r.x + 5, r.y + 1, 13, job.empty() ? rgb(190, 186, 176) : rgb(40, 36, 30), -1);
            if (!job.empty()) text(job.c_str(), r.x + r.width - 4, r.y + 14, 13, rgb(150, 70, 12), 1);
            if (hot && armed && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
                pushCmd(fxui::FretCancelBind);
                pushCmd(fxui::FretAssignKey, gMapStr, gMapFret, (float)c.vk);
                gMapStr = -1;
            }
            x += unit * c.w;
        }
        y += rowH;
    }
    const float bx = ed.x + ed.width - 166;
    if (pillButton(Rectangle{ bx, ed.y + 34, 150, 32 }, "Clear this key") && armed) { pushCmd(fxui::FretCancelBind); pushCmd(fxui::FretAssignKey, gMapStr, gMapFret, -1.f); gMapStr = -1; }
    if (pillButton(Rectangle{ bx, ed.y + 74, 150, 32 }, "Reset all keys")) { pushCmd(fxui::FretResetLayout); gMapStr = -1; }
    if (pillButton(Rectangle{ bx, ed.y + 114, 150, 32 }, "Done")) { pushCmd(fxui::FretCancelBind); gFretMapMode = false; gFretTab = 0; gMapStr = -1; }
    text("Saved as you go.", bx + 75, ed.y + 156, 15, kDim);
}

Baked gFretWood;

bool tabButton(Rectangle r, const char* label, bool on) {
    const bool hot = hit(r);
    DrawRectangleRounded(r, 0.3f, 8, on ? kAccent : hot ? rgb(62, 58, 54) : rgb(42, 39, 36));
    text(label, r.x + r.width * 0.5f, r.y + r.height * 0.5f - 9, 18, on ? rgb(24, 18, 10) : kInk);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

// ── Live play: the keyboard as the headless Floyd guitar (GuitarLiveKeys.h) ──
Color liveGroupColor(int grp) {
    switch (grp) {
        case guitarlive::GFret:  return rgb(214, 150, 64);
        case guitarlive::GPick:  return rgb(70, 190, 130);
        case guitarlive::GTrig:  return rgb(120, 150, 230);
        case guitarlive::GExpr:  return rgb(220, 100, 120);
        case guitarlive::GBar:   return rgb(200, 200, 210);
        case guitarlive::GChord: return rgb(180, 120, 220);
        case guitarlive::GElec:  return rgb(230, 200, 90);
        case guitarlive::GPiano: return rgb(236, 228, 206);
        default:                 return rgb(130, 130, 136);
    }
}

void drawFretLive() {
    const fxui::FretLive& L = g->fretLive;
    const float U = 58.f, X0 = 30.f, Y0 = 70.f;
    // mode switch
    if (pillButton(Rectangle{ FretW - 330, 16, 160, 32 }, L.live ? "Live keys: ON" : "Live keys: OFF", L.live != 0, kLive))
        pushCmd(fxui::FretLiveMode, L.live ? 0 : 1);
    if (!L.live) text("Live keys are off: the keyboard plays the strings you built (Play / Map keys tabs).", X0, Y0, 18, kDim, -1);

    // the keyboard
    int n = 0;
    const guitarlive::Key* keys = guitarlive::keys(n);
    for (int i = 0; i < n; ++i) {
        const guitarlive::Key& k = keys[i];
        const float rowY = Y0 + (k.row == 0 ? 0.f : 22.f + k.row * (U + 6));
        const Rectangle r{ X0 + k.col * U, rowY, k.width * U - 6, k.row == 0 ? U * 0.7f : U };
        const bool down = k.vk >= 0 && k.vk < 256 && g->capDown[k.vk];
        bool on = down;
        if (k.fn == guitarlive::Pickup) on = on || L.pickup == k.arg;
        if (k.fn == guitarlive::SustainToggle) on = on || L.sustain;
        if (k.fn == guitarlive::LetRing) on = on || L.letRing;
        const Color c = liveGroupColor(k.group);
        DrawRectangleRounded(Rectangle{ r.x + 1, r.y + 3, r.width, r.height }, 0.16f, 6, rgb(0, 0, 0, 140));
        DrawRectangleRounded(r, 0.16f, 6, on ? mix(c, WHITE, 0.25f) : mix(rgb(30, 28, 27), c, 0.22f));
        DrawRectangleRoundedLinesEx(r, 0.16f, 6, on ? 2.5f : 1.f, on ? WHITE : mix(rgb(60, 56, 52), c, 0.5f));
        text(k.cap, r.x + 6, r.y + 4, 13, on ? rgb(20, 18, 14) : mix(kDim, c, 0.4f), -1);
        std::string what = k.what;
        if (k.fn == guitarlive::Fret && k.arg > 0) what = std::to_string(L.position + k.arg);   // the real fret it gives now
        text(what.c_str(), r.x + r.width * 0.5f, r.y + r.height - (k.row == 0 ? 18 : 22), k.row == 0 ? 12.f : 14.f, on ? rgb(20, 18, 14) : kInk);
    }
    // legend
    const char* legend[] = { "frets", "pick / strum", "triggers", "bends, mute", "bar", "chords", "electrics", "piano", "hold to change" };
    for (int gi = 0; gi < 9; ++gi) {
        const float lx = X0 + gi * 118.f, ly = Y0 + 22 + 6 * (U + 6) + 4;
        DrawRectangleRounded(Rectangle{ lx, ly, 14, 14 }, 0.3f, 4, liveGroupColor(gi));
        text(legend[gi], lx + 20, ly - 1, 13, kDim, -1);
    }

    // the neck, as the keys have it now
    const float NY = Y0 + 22 + 6 * (U + 6) + 40, NX = X0 + 60, NW = FretW - NX - 330, NH = 132;
    DrawRectangleRounded(Rectangle{ NX - 4, NY - 4, NW + 8, NH + 8 }, 0.04f, 4, rgb(16, 12, 9));
    DrawRectangle((int)NX, (int)NY, (int)NW, (int)NH, rgb(54, 32, 22));
    const int frets = 16;
    auto fx = [&](float f) { return NX + NW * (1.f - std::pow(2.f, -f / 12.f)) / (1.f - std::pow(2.f, -(float)frets / 12.f)); };
    for (int f = 1; f <= frets; ++f) {   // wires only on the fretted half (G B e), lines on the fretless half
        DrawLineEx(Vector2{ fx((float)f), NY }, Vector2{ fx((float)f), NY + NH * 0.5f }, 2.f, rgb(200, 200, 206));
        DrawLineEx(Vector2{ fx((float)f), NY + NH * 0.5f }, Vector2{ fx((float)f), NY + NH }, 1.f, rgb(110, 80, 60));
        char b[8]; sprintf_s(b, "%d", f); text(b, (fx((float)f) + fx((float)f - 1)) * 0.5f, NY + NH + 6, 12, kDim);
    }
    if (L.position > 0) {   // where the hand is
        const float a = fx((float)L.position), b = fx((float)std::min(frets, L.position + 4));
        DrawRectangle((int)a, (int)NY, (int)(b - a), (int)NH, rgb(255, 210, 120, 30));
    }
    static const char* sn[6] = { "E", "A", "D", "G", "B", "e" };
    for (int s = 0; s < 6; ++s) {
        const float y = NY + NH - (s + 0.5f) * NH / 6.f;
        DrawLineEx(Vector2{ NX, y }, Vector2{ NX + NW, y }, 2.6f - s * 0.3f, s < 3 ? rgb(196, 170, 126) : rgb(228, 230, 236));
        text(sn[s], NX - 22, y - 9, 15, L.focus == s ? kAccent : kDim, -1);
        const int f = L.stringFret[s];
        if (f >= 0) {
            const float x = f == 0 ? NX + 6 : (fx((float)f) + fx((float)f - 1)) * 0.5f;
            DrawCircleV(Vector2{ x, y }, 9, L.stringOn[s] ? kLive : rgb(70, 110, 90));
            if (L.trig[s]) text(L.trig[s] > 0 ? "^" : "v", x + 12, y - 9, 15, rgb(120, 150, 230), -1);
        }
    }
    // state
    const float SX = FretW - 300, SY = NY - 6;
    static const char* pick[4] = { "bridge H", "single", "Sus", "neck H" };
    static const char* chords[5] = { "power", "major", "minor", "7th", "sus4" };
    char b[160];
    sprintf_s(b, "hand at fret %d", L.position); text(b, SX, SY, 16, kInk, -1);
    sprintf_s(b, "pickup %s   sustain %s", pick[std::clamp(L.pickup, 0, 3)], L.sustain ? "on" : "off"); text(b, SX, SY + 22, 14, kDim, -1);
    sprintf_s(b, "chord %s", L.chord >= 0 ? chords[std::clamp(L.chord, 0, 4)] : "-"); text(b, SX, SY + 42, 14, kDim, -1);
    sprintf_s(b, "pick %.0f mm from the bridge", L.pickMm); text(b, SX, SY + 62, 14, kDim, -1);
    sprintf_s(b, "bar %s%s   %s%s", L.bar < 0 ? "pulled" : L.bar > 0 ? "diving" : "free", L.wobble ? ", shaking" : "", L.letRing ? "let ring" : "", L.palm ? "  palm" : "");
    text(b, SX, SY + 82, 14, kDim, -1);
    text(L.last, SX, SY + 110, 16, kAccent, -1);
    text("Only while LEPP has this input selected; the keys still reach other windows.", X0, FretH - 26, 13, kDim, -1);
}

void drawFret() {
    DrawRectangleGradientV(0, 0, (int)FretW, (int)FretH, rgb(32, 29, 27), rgb(18, 16, 15));
    text("Guitar Fretboard", 30, 16, 28, kInk, -1);
    classicSwitch(FretW - 158, 16);
    if (tabButton(Rectangle{ 300, 14, 110, 36 }, "Play", gFretTab == 0) && gFretTab != 0) { gFretTab = 0; gFretMapMode = false; gMapStr = -1; pushCmd(fxui::FretCancelBind); }
    if (tabButton(Rectangle{ 416, 14, 130, 36 }, "Map keys", gFretTab == 1) && gFretTab != 1) { gFretTab = 1; gFretMapMode = true; gMapStr = -1; }
    if (tabButton(Rectangle{ 552, 14, 170, 36 }, "Tune & build", gFretTab == 2) && gFretTab != 2) { gFretTab = 2; gFretMapMode = false; gMapStr = -1; pushCmd(fxui::FretCancelBind); }
    if (tabButton(Rectangle{ 728, 14, 150, 36 }, "Live play", gFretTab == 3) && gFretTab != 3) { gFretTab = 3; gFretMapMode = false; gMapStr = -1; pushCmd(fxui::FretCancelBind); }
    {   static bool first = true; if (first && g->fretLive.live) gFretTab = 3; first = false; }
    if (gFretMapMode) gFretTab = 1;
    if (gFretTab == 3) { drawFretLive(); return; }
    {   // Armed, then the host saw it, then it stopped listening: the key arrived.
        static bool seen = false;
        const bool listening = g->bindString >= 0 || g->bindFretString >= 0;
        if (gMapStr < 0) seen = false;
        else if (listening) seen = true;
        else if (seen) { gMapStr = -1; seen = false; }
    }

    const int n = std::min<int>(g->stringCount, fxui::kMaxStrings);
    // Left to right: the open note at the nut, the frets, the pick pad.
    const float tagW = 92, pickW = 118, boardX = 30 + tagW + 12, boardW = FretW - 60 - tagW - pickW - 24;
    const float areaY = 92, areaH = 438;
    const float rowH = n > 0 ? std::min(areaH / n, 92.f) : 92.f;
    const float boardH = rowH * std::max(n, 1), boardY = areaY + (areaH - boardH) * 0.5f;
    if (!gFretWood.tex.id)
        gFretWood = bakeShape({ {0, 0}, {boardW, 0}, {boardW, areaH}, {0, areaH} }, [](const ShadeIn& s) {
            const float streak = wobble(s.x * 0.01f, s.y * 0.5f) * 0.6f + wobble(s.x * 0.04f, s.y * 1.2f) * 0.4f;
            return mix(rgb(30, 17, 11), rgb(70, 42, 27), streak);
        });
    DrawRectangleRounded(Rectangle{ boardX - 3, boardY + 5, boardW + 6, boardH + 2 }, 0.02f, 4, rgb(0, 0, 0, 120));
    DrawTextureRec(gFretWood.tex, Rectangle{ 0, 0, boardW, boardH }, Vector2{ boardX, boardY }, WHITE);
    DrawRectangleGradientH((int)boardX - 8, (int)boardY, 8, (int)boardH, rgb(250, 246, 230), rgb(196, 190, 168));   // nut
    if (n == 0) { text("No strings yet. Add one under Tune & build.", boardX + 40, boardY + 30, 22, kInk, -1); }

    // Frets sit where a real neck has them: the spacing shrinks toward the body.
    float maxPos = 0.3f;
    for (int i = 0; i < n; ++i) for (int f = 0; f < g->strings[i].fretCount; ++f) maxPos = std::max(maxPos, g->strings[i].frets[f].pos);
    maxPos = std::min(maxPos * 1.04f, 0.97f);
    auto xOfPos = [&](float pos) { return boardX + boardW * pos / maxPos; };

    // Standard position markers + fret numbers, from the first string with frets
    for (int m = 1; m <= 24; ++m) {
        const float x1 = xOfPos(1.f - std::pow(2.f, -m / 12.f));
        if (x1 > boardX + boardW) break;
        const float x0 = xOfPos(1.f - std::pow(2.f, -(m - 1) / 12.f));
        if (m == 3 || m == 5 || m == 7 || m == 9 || m == 12 || m == 15 || m == 17 || m == 19 || m == 21 || m == 24 || x1 - x0 > 34)
            text(std::to_string(m).c_str(), (x0 + x1) * 0.5f, boardY - 22, 15, (m == 12 || m == 24) ? kAccent : kDim);
    }

    const bool leftPressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT), rightPressed = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT);
    for (int i = 0; i < n; ++i) {
        const fxui::LiveString& s = g->strings[i];
        const float y0 = boardY + i * rowH, cy = y0 + rowH * 0.5f;
        const bool selected = gFretSelected == i;

        // Open note at the nut
        const Rectangle tag{ 30, y0 + 3, tagW, rowH - 6 };
        DrawRectangleRounded(tag, 0.16f, 6, selected && gFretTab == 2 ? rgb(84, 66, 40) : rgb(44, 40, 37));
        text(s.openNote, tag.x + tag.width * 0.5f, cy - 15, 28, kInk);
        if (hit(tag) && leftPressed) gFretSelected = i;

        // Wire
        const float thick = std::clamp(s.diameter * 2.4f, 1.2f, 4.f);
        const Color wire = s.diameter > 0.6f ? rgb(206, 178, 126) : rgb(230, 232, 238);
        if (s.engaged) DrawLineEx(Vector2{ boardX, cy }, Vector2{ boardX + boardW, cy }, thick + 7.f, ColorAlpha(kLive, 0.28f));
        DrawLineEx(Vector2{ boardX, cy + 2 }, Vector2{ boardX + boardW, cy + 2 }, thick, rgb(0, 0, 0, 110));
        DrawLineEx(Vector2{ boardX, cy }, Vector2{ boardX + boardW, cy }, thick, wire);

        // A key-cap between each pair of frets: this is what you press.
        float prevX = boardX;
        for (int f = 0; f < s.fretCount; ++f) {
            const fxui::LiveFret& fr = s.frets[f];
            const float x = xOfPos(fr.pos), cellW = x - prevX, mid = (prevX + x) * 0.5f;
            const Rectangle cell{ prevX + 1, y0, cellW - 2, rowH };
            const bool hot = hit(cell), armed = g->bindFretString == i && g->bindFret == f;
            const bool assigned = fr.vk >= 0;
            const float capW = std::min(cellW - 8.f, 46.f), capH = std::clamp(rowH - 22.f, 16.f, 34.f);
            const Rectangle cap{ mid - capW * 0.5f, cy - capH * 0.5f - (rowH >= 56 ? 7.f : 0.f), capW, capH };
            if (fr.held) DrawCircleGradient(Vector2{ mid, cy }, rowH * 0.62f, ColorAlpha(kLive, 0.7f), ColorAlpha(kLive, 0.f));
            if (capW >= 14) {
                DrawRectangleRounded(Rectangle{ cap.x, cap.y + 3, cap.width, cap.height }, 0.25f, 6, rgb(0, 0, 0, 150));
                const Color face = armed ? kAccent : fr.held ? mix(kLive, WHITE, 0.3f) : hot ? rgb(255, 250, 236) : assigned ? rgb(232, 226, 210) : rgb(84, 76, 68);
                DrawRectangleRounded(cap, 0.25f, 6, face);
                text(armed ? "?" : assigned ? fr.key : "-", cap.x + cap.width * 0.5f, cap.y + capH * 0.5f - 10, std::strlen(fr.key) > 2 ? 12.f : 19.f, rgb(34, 28, 22));
            }
            if (rowH >= 56 && cellW > 26) text(fr.note, mid, cap.y + capH + 4, 14, fr.held ? WHITE : rgb(206, 190, 160));
            if (hot) {
                if (leftPressed && gFretTab == 1) { gMapStr = i; gMapFret = f; pushCmd(fxui::FretBindFret, i, f); }
                else if (leftPressed) { gFretSelected = i; gFretHeldStr = i; gFretHeldFret = f; pushCmd(fxui::FretPress, i, f, 1.f); }
                if (rightPressed) { gFretTab = 1; gFretMapMode = true; gMapStr = i; gMapFret = f; pushCmd(fxui::FretBindFret, i, f); }
            }
            if (i == 0 || true) {
                DrawLineEx(Vector2{ x + 1.5f, y0 }, Vector2{ x + 1.5f, y0 + rowH }, 2.f, rgb(10, 6, 4, 150));
                DrawLineEx(Vector2{ x, y0 }, Vector2{ x, y0 + rowH }, 2.4f, rgb(186, 186, 192));
            }
            prevX = x;
        }

        // Pick pad: hold this key and the string sounds, at whatever fret is held.
        const Rectangle pick{ boardX + boardW + 12, y0 + 3, pickW, rowH - 6 };
        const bool armedS = g->bindString == i, hotP = hit(pick);
        DrawRectangleRounded(Rectangle{ pick.x, pick.y + 3, pick.width, pick.height }, 0.16f, 6, rgb(0, 0, 0, 130));
        DrawRectangleRounded(pick, 0.16f, 6, armedS ? kAccent : s.engaged ? mix(kLive, BLACK, 0.12f) : hotP ? rgb(96, 62, 34) : rgb(72, 46, 26));
        if (rowH >= 56) text("PICK", pick.x + pick.width * 0.5f, cy - 26, 13, s.engaged || armedS ? rgb(20, 40, 28) : rgb(200, 170, 130));
        text(armedS ? "?" : s.key, pick.x + pick.width * 0.5f, cy - (rowH >= 56 ? 7 : 11), std::strlen(s.key) > 6 ? 16.f : 20.f, s.engaged || armedS ? rgb(10, 20, 14) : rgb(250, 236, 210));
        if (hotP) {
            if (leftPressed && gFretTab == 1) { gMapStr = i; gMapFret = -1; pushCmd(fxui::FretBindString, i); }
            else if (leftPressed) { gFretSelected = i; gFretHeldStr = i; gFretHeldFret = -1; pushCmd(fxui::FretPress, i, -1, 1.f); }
            if (rightPressed) { gFretTab = 1; gFretMapMode = true; gMapStr = i; gMapFret = -1; pushCmd(fxui::FretBindString, i); }
        }
    }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && gFretHeldStr >= 0) {
        pushCmd(fxui::FretPress, gFretHeldStr, gFretHeldFret, 0.f);
        gFretHeldStr = -1;
    }

    // What the bottom panel shows depends on the tab.
    const Rectangle ed{ 30, 546, FretW - 60, 222 };
    if (gFretTab == 1) { drawFretKeyMap(ed); return; }
    DrawRectangleRounded(ed, 0.05f, 6, rgb(40, 36, 33));
    if (n == 0 && gFretTab == 0) return;

    if (gFretTab == 0) {
        // Plain words for how it works, and what is sounding now.
        text("How to play", ed.x + 24, ed.y + 18, 20, kAccent, -1);
        text("Left hand: hold a key on the neck to choose the note.", ed.x + 24, ed.y + 54, 19, kInk, -1);
        text("Right hand: press a PICK key to sound that string.", ed.x + 24, ed.y + 84, 19, kInk, -1);
        text("The mouse works too: hold a fret or a PICK pad.", ed.x + 24, ed.y + 114, 19, kDim, -1);
        text("Hold Space while picking for a pinch harmonic.", ed.x + 24, ed.y + 144, 19, kDim, -1);
        if (pillButton(Rectangle{ ed.x + 24, ed.y + 176, 120, 32 }, "Pinch", g->pinch != 0)) pushCmd(fxui::FretPinch, 0, 0, g->pinch ? 0.f : 1.f);
        if (pillButton(Rectangle{ ed.x + 154, ed.y + 176, 120, 32 }, "Build-up", g->cumulative != 0)) pushCmd(fxui::FretCumulative, 0, 0, g->cumulative ? 0.f : 1.f);
        text("Sounding now", ed.x + 720, ed.y + 18, 20, kAccent, -1);
        std::string sounding;
        for (int i = 0; i < n; ++i) if (g->strings[i].engaged) sounding += midiName(midiOf(g->strings[i].hz)) + "   ";
        text(sounding.empty() ? "-" : sounding.c_str(), ed.x + 720, ed.y + 60, 58, sounding.empty() ? kDim : kLive, -1);
        return;
    }

    // Tune & build: pick a string on the left, then turn it to any pitch.
    gFretSelected = std::clamp(gFretSelected, 0, std::max(0, n - 1));
    const float colNote = ed.x + 20, colPhys = ed.x + 330, colFret = ed.x + 800, colGtr = ed.x + 1040;
    text("GUITAR", colGtr, ed.y + 12, 15, kAccent, -1);
    if (pillButton(Rectangle{ colGtr, ed.y + 34, 130, 30 }, "+ Add string")) { pushCmd(fxui::FretAddString); gFretSelected = n; }
    if (pillButton(Rectangle{ colGtr + 138, ed.y + 34, 130, 30 }, "Back to config")) pushCmd(fxui::FretResetLayout);
    static const char* tunings[6] = { "Standard", "Drop D", "DADGAD", "Open G", "7-string", "Bass" };
    for (int k = 0; k < 6; ++k)
        if (pillButton(Rectangle{ colGtr + (k % 2) * 138.f, ed.y + 72 + (k / 2) * 36.f, 130, 30 }, tunings[k])) { pushCmd(fxui::FretTuningPreset, k); gFretSelected = 0; }
    text("Tunings replace every string.", colGtr, ed.y + 184, 14, kDim, -1);
    if (n == 0) return;
    const fxui::LiveString& s = g->strings[gFretSelected];

    // Pitch: like turning the peg
    char title[32]; sprintf_s(title, "STRING %d", gFretSelected + 1);
    text(title, colNote, ed.y + 12, 15, kAccent, -1);
    const float midiExact = s.openHz > 0 ? 69.f + 12.f * std::log2(s.openHz / 440.f) : 45.f;
    const int nearestMidi = (int)std::lround(midiExact);
    const float cents = (midiExact - nearestMidi) * 100.f;
    text(midiName(nearestMidi).c_str(), colNote + 138, ed.y + 30, 50, kInk);
    auto step = [&](Rectangle r, const char* label, int semis) {
        if (pillButton(r, label)) pushCmd(fxui::FretTune, gFretSelected, 0, s.openHz * std::pow(2.f, semis / 12.f));
    };
    step(Rectangle{ colNote, ed.y + 36, 44, 32 }, "-12", -12);
    step(Rectangle{ colNote + 50, ed.y + 36, 38, 32 }, "-1", -1);
    step(Rectangle{ colNote + 188, ed.y + 36, 38, 32 }, "+1", 1);
    step(Rectangle{ colNote + 232, ed.y + 36, 44, 32 }, "+12", 12);
    char cb[32]; sprintf_s(cb, "%+.0f c   %.2f Hz", cents, s.openHz);
    float ct = (cents + 50.f) / 100.f, ctNew = ct;
    if (hSlider(20, Rectangle{ colNote, ed.y + 118, 276, 12 }, "Fine tune", cb, std::clamp(ct, 0.f, 1.f), ctNew) && ctNew != ct)
        pushCmd(fxui::FretTune, gFretSelected, 0, 440.f * std::pow(2.f, (nearestMidi + (ctNew * 100.f - 50.f) / 100.f - 69.f) / 12.f));
    if (pillButton(Rectangle{ colNote, ed.y + 160, 276, 32 }, "Remove this string")) pushCmd(fxui::FretRemoveString, gFretSelected);

    // The physical string: change one and the pitch follows
    text("THE PHYSICAL STRING", colPhys, ed.y + 12, 15, kAccent, -1);
    struct Ph { const char* label; const char* fmt; float value, lo, hi; };
    const Ph ph[4] = { { "Length", "%.3f m", s.length, 0.2f, 1.2f }, { "Thickness", "%.2f mm", s.diameter, 0.2f, 2.f },
                       { "Density", "%.0f kg/m3", s.density, 1000.f, 20000.f }, { "Tension", "%.0f N", s.tension, 5.f, 1000.f } };
    for (int k = 0; k < 4; ++k) {
        const Rectangle r{ colPhys + (k % 2) * 225.f, ed.y + 66 + (k / 2) * 76.f, 200, 12 };
        char v[32]; sprintf_s(v, ph[k].fmt, ph[k].value);
        float tv = (ph[k].value - ph[k].lo) / (ph[k].hi - ph[k].lo), nv = tv;
        if (hSlider(k, r, ph[k].label, v, std::clamp(tv, 0.f, 1.f), nv) && nv != tv) pushCmd(fxui::FretSetPhysical, gFretSelected, k, ph[k].lo + nv * (ph[k].hi - ph[k].lo));
    }

    // Frets
    char ft[32]; sprintf_s(ft, "FRETS: %d", s.fretCount);
    text(ft, colFret, ed.y + 12, 15, kAccent, -1);
    if (pillButton(Rectangle{ colFret, ed.y + 34, 104, 30 }, "12 frets")) pushCmd(fxui::FretFill, gFretSelected, 12);
    if (pillButton(Rectangle{ colFret + 112, ed.y + 34, 104, 30 }, "24 frets")) pushCmd(fxui::FretFill, gFretSelected, 24);
    char pv[48]; sprintf_s(pv, "+%.1f st", -12.f * std::log2(1.f - gFretNew));
    float nt = (gFretNew - 0.01f) / 0.95f;
    if (hSlider(10, Rectangle{ colFret, ed.y + 104, 216, 12 }, "A fret anywhere", pv, nt, nt)) gFretNew = 0.01f + nt * 0.95f;
    if (pillButton(Rectangle{ colFret, ed.y + 130, 104, 30 }, "+ Add")) pushCmd(fxui::FretAddFret, gFretSelected, 0, gFretNew);
    if (pillButton(Rectangle{ colFret + 112, ed.y + 130, 104, 30 }, "- Last") && s.fretCount > 0) pushCmd(fxui::FretRemoveFret, gFretSelected, s.fretCount - 1);
}

// ── The computer keyboard + piano ───────────────────────────────────────────
const std::vector<std::vector<Cap>>& keyRows() {
    static const std::vector<std::vector<Cap>> rows = {
        { {"`",0xC0,1},{"1",'1',1},{"2",'2',1},{"3",'3',1},{"4",'4',1},{"5",'5',1},{"6",'6',1},{"7",'7',1},{"8",'8',1},{"9",'9',1},{"0",'0',1},{"-",0xBD,1},{"=",0xBB,1},{"Bksp",0x08,2} },
        { {"Tab",0x09,1.5f},{"Q",'Q',1},{"W",'W',1},{"E",'E',1},{"R",'R',1},{"T",'T',1},{"Y",'Y',1},{"U",'U',1},{"I",'I',1},{"O",'O',1},{"P",'P',1},{"[",0xDB,1},{"]",0xDD,1},{"\\",0xDC,1.5f} },
        { {"Caps",0x14,1.75f},{"A",'A',1},{"S",'S',1},{"D",'D',1},{"F",'F',1},{"G",'G',1},{"H",'H',1},{"J",'J',1},{"K",'K',1},{"L",'L',1},{";",0xBA,1},{"'",0xDE,1},{"Enter",0x0D,2.25f} },
        { {"Shift",0xA0,2.25f},{"Z",'Z',1},{"X",'X',1},{"C",'C',1},{"V",'V',1},{"B",'B',1},{"N",'N',1},{"M",'M',1},{",",0xBC,1},{".",0xBE,1},{"/",0xBF,1},{"Shift",0xA1,2.75f} },
        { {"Ctrl",0xA2,1.5f},{"Alt",0xA4,1.5f},{"Space",0x20,8.f},{"Left",0x25,1},{"Up",0x26,1},{"Down",0x28,1},{"Right",0x27,1} },
    };
    return rows;
}
int gCapHeldVk = -1, gCapHeldNote = 0, gCapSelected = -1, gKeyPianoHeld = -1;

void drawKeys() {
    ClearBackground(rgb(30, 31, 36));
    text("KEYBOARD", 30, 18, 26, kInk, -1);
    text("Lit = held right now. Click a key to play it. Right-click a key, then click a piano key, to change its note.", 200, 25, 17, kDim, -1);
    classicSwitch(KeysW - 158, 14);
    const Rectangle deck{ 30, 62, KeysW - 60, 396 };
    DrawRectangleRounded(Rectangle{ deck.x + 3, deck.y + 6, deck.width, deck.height }, 0.04f, 8, rgb(0, 0, 0, 130));
    DrawRectangleRounded(deck, 0.04f, 8, rgb(58, 60, 68));
    const float unit = (deck.width - 36) / 15.f;
    float y = deck.y + 16;
    for (const auto& row : keyRows()) {
        float x = deck.x + 18;
        for (const Cap& c : row) {
            const Rectangle r{ x, y, unit * c.w - 6, 68 };
            const int note = g->capNote[c.vk];
            const bool mapped = note != -999, down = g->capDown[c.vk] != 0, hot = hit(r), sel = gCapSelected == c.vk;
            const Color top = down ? mix(kLive, WHITE, 0.35f) : sel ? rgb(250, 200, 110) : mapped ? rgb(244, 240, 228) : rgb(116, 118, 126);
            const Color bottom = down ? kLive : sel ? rgb(226, 160, 60) : mapped ? rgb(206, 200, 186) : rgb(92, 94, 102);
            const float press = down ? 3.f : 0.f;
            DrawRectangleRounded(Rectangle{ r.x, r.y + 4, r.width, r.height }, 0.16f, 6, rgb(20, 20, 24));
            const Rectangle f{ r.x, r.y + press, r.width, r.height };
            DrawRectangleRounded(f, 0.16f, 6, bottom);
            DrawRectangleRounded(Rectangle{ f.x + 3, f.y + 3, f.width - 6, f.height - 14 }, 0.16f, 6, top);
            text(c.label, f.x + 10, f.y + 7, 18, mapped ? rgb(40, 38, 34) : rgb(40, 42, 48), -1);
            if (mapped) {
                const std::string lbl = note == -1 ? "sustain" : note == -2 ? "sosten." : note == -3 ? "soft" : midiName(note);
                text(lbl.c_str(), f.x + f.width - 8, f.y + f.height - 32, 16, down ? rgb(10, 50, 30) : rgb(170, 84, 16), 1);
            }
            if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && mapped && note >= 0) { gCapHeldVk = c.vk; gCapHeldNote = note; pushCmd(fxui::KeyNote, c.vk, note, 1.f); }
            if (hot && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) gCapSelected = sel ? -1 : c.vk;
            x += unit * c.w;
        }
        y += 76;
    }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && gCapHeldVk >= 0) { pushCmd(fxui::KeyNote, gCapHeldVk, gCapHeldNote, 0.f); gCapHeldVk = -1; }

    const char* pn[3] = { "SUSTAIN", "SOSTENUTO", "SOFT" };
    for (int p = 0; p < 3; ++p) {
        const Vector2 c{ 60.f + p * 170.f, 484 };
        DrawCircleV(c, 8, g->pedals[p] ? kAccent : rgb(60, 56, 50));
        text(pn[p], c.x + 16, c.y - 9, 16, g->pedals[p] ? kInk : kDim, -1);
    }
    if (gCapSelected >= 0) text("Now click the note it should play.", KeysW - 30, 475, 18, kAccent, 1);
    int32_t lv[128]; for (int n = 0; n < 128; ++n) lv[n] = g->keyLevel[n];
    const int under = drawPiano(Rectangle{ 30, 510, KeysW - 60, 200 }, 21, 108, lv, kLive);
    if (under >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (gCapSelected >= 0) { pushCmd(fxui::KeyBind, gCapSelected, under); gCapSelected = -1; }
        else { gKeyPianoHeld = under; pushCmd(fxui::KeyNote, 0, under, 1.f); }
    }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && gKeyPianoHeld >= 0) { pushCmd(fxui::KeyNote, 0, gKeyPianoHeld, 0.f); gKeyPianoHeld = -1; }
}

// ── The MIDI controller ─────────────────────────────────────────────────────
int gMidiHeld = -1;
void drawMidi() {
    ClearBackground(rgb(20, 22, 26));
    const Rectangle body{ 24, 24, MidiW - 48, MidiH - 48 };
    DrawRectangleRounded(Rectangle{ body.x + 4, body.y + 8, body.width, body.height }, 0.03f, 8, rgb(0, 0, 0, 150));
    DrawRectangleGradientV((int)body.x, (int)body.y, (int)body.width, (int)body.height, rgb(52, 54, 60), rgb(30, 31, 36));
    text("LEPP", body.x + 30, body.y + 22, 40, kInk, -1);
    text("MIDI CONTROLLER", body.x + 34, body.y + 68, 16, kDim, -1);
    classicSwitch(MidiW - 196, 42);

    // Activity
    int active = 0, last = -1, lastVel = 0;
    for (int n = 0; n < 128; ++n) if (g->keyLevel[n] > 0) { ++active; last = n; lastVel = g->keyLevel[n]; }
    DrawCircleGradient(Vector2{ body.x + 270, body.y + 50 }, active ? 26.f : 12.f, active ? ColorAlpha(kLive, 0.9f) : rgb(30, 44, 34), active ? ColorAlpha(kLive, 0.f) : rgb(20, 24, 22));
    text("MIDI IN", body.x + 248, body.y + 74, 14, kDim, -1);

    // Display: port + what is held
    const Rectangle lcd{ body.x + 340, body.y + 18, 520, 118 };
    DrawRectangleRounded(lcd, 0.08f, 6, rgb(10, 22, 18));
    DrawRectangleRoundedLinesEx(lcd, 0.08f, 6, 2.f, rgb(60, 70, 66));
    const bool hasPort = g->textSelected >= 0 && g->textSelected < g->textCount;
    text(g->textCount == 0 ? "No MIDI device found" : hasPort ? g->text[g->textSelected] : "No port open: pick one", lcd.x + 14, lcd.y + 10, 18, rgb(120, 240, 180), -1);
    std::string held;
    for (int n = 0; n < 128 && held.size() < 34; ++n) if (g->keyLevel[n] > 0) held += midiName(n) + " ";
    text(held.empty() ? "-" : held.c_str(), lcd.x + 14, lcd.y + 42, 30, rgb(170, 255, 210), -1);
    if (last >= 0) { char v[32]; sprintf_s(v, "velocity %d", lastVel); text(v, lcd.x + 14, lcd.y + 88, 16, rgb(100, 190, 150), -1); }

    if (pillButton(Rectangle{ lcd.x + lcd.width + 14, body.y + 18, 34, 34 }, "<") && g->textCount > 0) pushCmd(fxui::MidiPort, (std::max(0, g->textSelected) + g->textCount - 1) % g->textCount);
    if (pillButton(Rectangle{ lcd.x + lcd.width + 54, body.y + 18, 34, 34 }, ">") && g->textCount > 0) pushCmd(fxui::MidiPort, (g->textSelected + 1) % g->textCount);
    if (pillButton(Rectangle{ lcd.x + lcd.width + 14, body.y + 60, 74, 30 }, "Rescan")) pushCmd(fxui::MidiRefresh);
    if (g->paramCount > 0) {
        const bool raw = g->params[0].value >= 0.5f;
        if (pillButton(Rectangle{ lcd.x + lcd.width + 14, body.y + 98, 74, 30 }, "Raw", raw)) send(0, raw ? 0.f : 1.f);
    }

    // Pedals
    const char* pn[3] = { "SUSTAIN", "SOSTENUTO", "SOFT" };
    for (int p = 0; p < 3; ++p) {
        const Rectangle r{ body.x + 990 + p * 96.f, body.y + 92, 86, 44 };
        DrawRectangleRounded(r, 0.2f, 6, g->pedals[p] ? kAccent : rgb(50, 50, 56));
        text(pn[p], r.x + r.width * 0.5f, r.y + 14, 13, g->pedals[p] ? rgb(30, 20, 8) : kDim);
    }

    // Log
    const Rectangle logBox{ body.x + 30, body.y + 106, 280, 44 };
    (void)logBox;
    const Rectangle logR{ body.x + 30, body.y + 500, body.width - 60, 138 };
    DrawRectangleRounded(logR, 0.06f, 6, rgb(14, 15, 18));
    text("LAST MESSAGES", logR.x + 14, logR.y + 8, 14, kDim, -1);
    for (int i = 0; i < g->logCount && i < 10; ++i) {
        const float col = logR.x + 14 + (i / 5) * 300.f, row = logR.y + 30 + (i % 5) * 21.f;
        text(g->log[i], col, row, 16, i == 0 ? kLive : kInk, -1);
    }
    if (g->logCount == 0) text("Play your controller. Everything it sends shows up here.", logR.x + 14, logR.y + 34, 16, kDim, -1);

    int32_t lv[128];
    for (int n = 0; n < 128; ++n) lv[n] = g->keyLevel[n];
    const int under = drawPiano(Rectangle{ body.x + 30, body.y + 160, body.width - 60, 320 }, 21, 108, lv, kLive);
    if (under >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { gMidiHeld = under; pushCmd(fxui::MidiNote, under, 0, 1.f); }
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT) && gMidiHeld >= 0) { pushCmd(fxui::MidiNote, gMidiHeld, 0, 0.f); gMidiHeld = -1; }
}

// ── The drum kit ────────────────────────────────────────────────────────────
int gDrumSelected = 0;
void drawDrums() {
    ClearBackground(rgb(26, 24, 28));
    text("DRUM KIT", 30, 18, 26, kInk, -1);
    text("Click to hit. Right-click, then press a key, to bind it.", 180, 25, 17, kDim, -1);
    classicSwitch(DrumW - 158, 14);
    if (pillButton(Rectangle{ DrumW - 300, 14, 132, 30 }, "+ Add drum")) pushCmd(fxui::DrumAdd);
    const int n = g->padCount;
    const int cols = n <= 4 ? std::max(1, n) : n <= 8 ? 4 : n <= 12 ? 6 : 8;
    const int rows = n ? (n + cols - 1) / cols : 1;
    const float cw = (DrumW - 300) / cols, ch = (DrumH - 70) / rows;
    for (int i = 0; i < n; ++i) {
        const fxui::LivePad& p = g->pads[i];
        const Vector2 c{ 20 + cw * (i % cols + 0.5f), 60 + ch * (i / cols + 0.5f) - 8 };
        const float r = std::min(std::min(cw, ch) * 0.42f, 42.f + p.radius * 6.f);
        const bool cymbal = p.height < 1.5f, sel = gDrumSelected == i, hot = hitCircle(c, r);
        const float hitv = std::clamp(p.hit, 0.f, 1.f);
        if (hitv > 0.02f) DrawCircleGradient(c, r * 1.35f, ColorAlpha(kAccent, 0.6f * hitv), ColorAlpha(kAccent, 0.f));
        DrawCircleV(Vector2{ c.x + 3, c.y + 7 }, r, rgb(0, 0, 0, 130));
        if (cymbal) {
            DrawCircleGradient(c, r, mix(rgb(250, 220, 120), WHITE, hitv * 0.5f), rgb(170, 124, 36));
            for (int k = 1; k < 6; ++k) DrawRing(c, r * k / 6.f, r * k / 6.f + 1.f, 0, 360, 48, rgb(120, 84, 24, 110));
            DrawCircleV(c, r * 0.1f, rgb(110, 80, 30));
        } else {
            DrawCircleV(c, r, rgb(140, 28, 30));
            DrawRing(c, r - 7, r, 0, 360, 48, rgb(200, 200, 206));
            for (int k = 0; k < 8; ++k) {
                const float a = k * 45.f * DEG2RAD;
                DrawCircleV(Vector2{ c.x + std::cos(a) * (r - 3.5f), c.y + std::sin(a) * (r - 3.5f) }, 3.f, rgb(90, 90, 96));
            }
            DrawCircleGradient(c, r - 7, mix(rgb(244, 240, 226), WHITE, hitv), rgb(208, 202, 186));
        }
        if (sel) DrawRing(c, r + 3, r + 6, 0, 360, 48, kAccent);
        text(p.name, c.x, c.y - 14, 22, rgb(40, 34, 26));
        char keyb[24]; sprintf_s(keyb, "[%s]", g->bindPad == i ? "press..." : p.key);
        text(keyb, c.x, c.y + 12, 15, rgb(90, 70, 40));
        text(p.material, c.x, c.y + r + 8, 14, kDim);
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { gDrumSelected = i; pushCmd(fxui::DrumHit, i); }
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) pushCmd(fxui::DrumBind, i);
    }
    // Shell of the selected drum + master
    const Rectangle ed{ DrumW - 270, 60, 250, DrumH - 80 };
    DrawRectangleRounded(ed, 0.04f, 6, rgb(44, 40, 44));
    if (n > 0) {
        gDrumSelected = std::clamp(gDrumSelected, 0, n - 1);
        const fxui::LivePad& p = g->pads[gDrumSelected];
        text(p.name, ed.x + 18, ed.y + 12, 26, kAccent, -1);
        char hz[32]; sprintf_s(hz, "%.0f Hz", p.fund);
        text(hz, ed.x + ed.width - 18, ed.y + 18, 16, kDim, 1);
        struct Ph { const char* label; float v, lo, hi; };
        const Ph ph[5] = { { "Width", p.radius, 1, 12 }, { "Depth", p.height, 0, 12 }, { "Material", p.materialF, 0, 7 }, { "Shape", p.shape, 0, 1 }, { "Decay", p.decay, 0.2f, 3 } };
        for (int k = 0; k < 5; ++k) {
            const Rectangle r{ ed.x + 18, ed.y + 82 + k * 66.f, ed.width - 36, 12 };
            char v[24]; sprintf_s(v, "%.2f", ph[k].v);
            if (k == 2) sprintf_s(v, "%s", p.material);
            float t = (ph[k].v - ph[k].lo) / (ph[k].hi - ph[k].lo), nt = t;
            if (hSlider(100 + k, r, ph[k].label, v, std::clamp(t, 0.f, 1.f), nt) && nt != t) pushCmd(fxui::DrumGeometry, gDrumSelected, k, ph[k].lo + nt * (ph[k].hi - ph[k].lo));
        }
        if (pillButton(Rectangle{ ed.x + 18, ed.y + 372, ed.width - 36, 32 }, "Remove drum")) pushCmd(fxui::DrumRemove, gDrumSelected);
    }
    if (g->paramCount >= 2) {
        DrawRectangleRounded(Rectangle{ ed.x + 12, ed.y + ed.height - 142, ed.width - 24, 130 }, 0.08f, 6, rgb(206, 196, 170));
        control(0, Vector2{ ed.x + 66, ed.y + ed.height - 92 }, rgb(206, 196, 170), 20);
        control(1, Vector2{ ed.x + 184, ed.y + ed.height - 92 }, rgb(206, 196, 170), 20);
    }
}

// ── The SoundFont: a combination-lock counter and a lever per channel ───────
constexpr float SfW = 1240, SfH = 900;
float gSfShown[16] = {}, gSfKick[16] = {}, gSfVel[16] = {};
bool  gSfInit = false;
int   gSfDrop = -1;     // channel whose list is open
int   gSfDragVol = -1;

// One numbered drum, seen through its window, rolling between digits.
void numberWheel(Rectangle r, float value) {
    const float v = std::fmod(value, 10.f), frac = v - std::floor(v);
    const int d0 = (int)std::floor(v) % 10, d1 = (d0 + 1) % 10;
    const Vector2 sp = GetWorldToScreen2D(Vector2{ r.x, r.y }, gCam);
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)r.height, rgb(250, 246, 232), rgb(226, 220, 200));
    BeginScissorMode((int)sp.x, (int)sp.y, (int)(r.width * gCam.zoom), (int)(r.height * gCam.zoom));
    const char a[2] = { (char)('0' + d0), 0 }, b[2] = { (char)('0' + d1), 0 };
    const float sz = r.height * 0.8f, cx = r.x + r.width * 0.5f, top = r.y + r.height * 0.5f - sz * 0.55f;
    text(a, cx, top - frac * r.height, sz, rgb(24, 22, 20));
    text(b, cx, top + (1.f - frac) * r.height, sz, rgb(24, 22, 20));
    EndScissorMode();
    // the curve of the drum
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)(r.height * 0.4f), rgb(0, 0, 0, 170), rgb(0, 0, 0, 0));
    DrawRectangleGradientV((int)r.x, (int)(r.y + r.height * 0.6f), (int)r.width, (int)(r.height * 0.4f), rgb(0, 0, 0, 0), rgb(0, 0, 0, 170));
    DrawRectangleLinesEx(r, 1.f, rgb(20, 20, 20));
}

// ── An old cassette deck: the tape in the door is the folder / file it plays ──
// The label shows the path; click the door to put another one in.
float gReelAngle = 0.f;

std::string elideLeft(const char* s, float size, float maxW) {   // "...\folder\file" that fits
    std::string t = s;
    if (MeasureTextEx(gFont, t.c_str(), size, size * 0.06f).x <= maxW) return t;
    while (t.size() > 4 && MeasureTextEx(gFont, ("..." + t).c_str(), size, size * 0.06f).x > maxW) t.erase(0, 1);
    return "..." + t;
}

void reel(Vector2 c, float r, float angle) {
    DrawCircleV(c, r, rgb(236, 232, 222));
    DrawCircleV(c, r * 0.62f, rgb(40, 38, 36));
    for (int k = 0; k < 6; ++k) {   // the teeth that grip the spindle
        const float a = angle + k * PI / 3.f;
        DrawLineEx(Vector2{ c.x + std::cos(a) * r * 0.25f, c.y + std::sin(a) * r * 0.25f },
                   Vector2{ c.x + std::cos(a) * r * 0.62f, c.y + std::sin(a) * r * 0.62f }, 3.f, rgb(236, 232, 222));
    }
    DrawCircleV(c, r * 0.18f, rgb(20, 20, 20));
}

// Returns true when the door was clicked.
bool cassetteDeck(Rectangle r, const char* path, const char* emptyText, const char* kind, bool spinning, bool blocked = false) {
    if (spinning) gReelAngle += GetFrameTime() * 2.4f;
    const bool hot = !blocked && hit(r);
    // the deck: brushed metal round a smoked-glass door
    DrawRectangleRounded(Rectangle{ r.x + 2, r.y + 4, r.width, r.height }, 0.08f, 8, rgb(0, 0, 0, 120));
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)r.height, rgb(92, 90, 86), rgb(54, 52, 50));
    DrawRectangleRoundedLinesEx(r, 0.08f, 8, 1.5f, rgb(130, 128, 122));
    const Rectangle door{ r.x + 10, r.y + 10, r.width - 20, r.height - 20 };
    DrawRectangleRounded(door, 0.06f, 8, hot ? rgb(30, 30, 34) : rgb(20, 20, 24));
    // the cassette, a little smaller than the door
    const float cw = std::min(door.width - 20, (door.height - 12) * 1.6f), ch = cw / 1.6f;
    const Rectangle cas{ door.x + (door.width - cw) * 0.5f, door.y + (door.height - ch) * 0.5f, cw, ch };
    DrawRectangleRounded(cas, 0.06f, 8, rgb(46, 44, 42));
    for (const Vector2 s : { Vector2{ cas.x + 8, cas.y + 8 }, Vector2{ cas.x + cw - 8, cas.y + 8 }, Vector2{ cas.x + 8, cas.y + ch - 8 }, Vector2{ cas.x + cw - 8, cas.y + ch - 8 } })
        DrawCircleV(s, 2.5f, rgb(120, 118, 112));   // screws
    // the label: the path written on it
    const Rectangle lab{ cas.x + cw * 0.06f, cas.y + ch * 0.08f, cw * 0.88f, ch * 0.56f };
    DrawRectangleRounded(lab, 0.05f, 6, rgb(234, 224, 196));
    DrawRectangle((int)lab.x, (int)(lab.y + lab.height * 0.18f), (int)lab.width, 3, rgb(200, 70, 50));
    DrawRectangle((int)lab.x, (int)(lab.y + lab.height * 0.18f) + 5, (int)lab.width, 3, rgb(235, 150, 50));
    text(kind, lab.x + 8, lab.y + 3, 11, rgb(120, 90, 60), -1);
    const bool have = path && *path;
    std::string shown = have ? path : emptyText;
    std::string leaf = shown;   // the folder / file name, big; the full path, small
    if (have) { const size_t cut = leaf.find_last_of("/\\", leaf.size() > 1 ? leaf.size() - 2 : 0); if (cut != std::string::npos) leaf = leaf.substr(cut + 1); }
    const float big = std::clamp(lab.height * 0.2f, 13.f, 22.f);
    text(elideLeft(leaf.c_str(), big, lab.width - 16).c_str(), lab.x + 8, lab.y + lab.height * 0.18f + 12, big, have ? rgb(30, 28, 26) : rgb(170, 60, 40), -1);
    if (have && lab.y + lab.height * 0.18f + 16 + big + 12 < lab.y + lab.height - ch * 0.17f)   // the full path, when the label has room above the reels
        text(elideLeft(shown.c_str(), 11, lab.width - 16).c_str(), lab.x + 8, lab.y + lab.height * 0.18f + 16 + big, 11, rgb(90, 80, 70), -1);
    // the window with the reels and the tape between them
    const Rectangle win{ cas.x + cw * 0.28f, lab.y + lab.height - ch * 0.17f, cw * 0.44f, ch * 0.16f };
    const float rr = ch * 0.12f;
    const Vector2 lc{ cas.x + cw * 0.3f, win.y + win.height * 0.5f }, rc{ cas.x + cw * 0.7f, win.y + win.height * 0.5f };
    DrawRectangleRounded(win, 0.5f, 6, rgb(20, 18, 16));
    DrawCircleV(lc, rr * 1.05f, rgb(70, 46, 30)); DrawCircleV(rc, rr * 0.8f, rgb(70, 46, 30));   // tape wound on each side
    reel(lc, rr * 0.7f, gReelAngle); reel(rc, rr * 0.7f, gReelAngle * 1.3f);
    // the bottom bridge, where the head touches the tape
    const float by = cas.y + ch * 0.8f;
    DrawTriangle(Vector2{ cas.x + cw * 0.2f, cas.y + ch }, Vector2{ cas.x + cw * 0.8f, cas.y + ch }, Vector2{ cas.x + cw * 0.74f, by }, rgb(60, 58, 56));
    DrawTriangle(Vector2{ cas.x + cw * 0.2f, cas.y + ch }, Vector2{ cas.x + cw * 0.74f, by }, Vector2{ cas.x + cw * 0.26f, by }, rgb(60, 58, 56));
    DrawRectangle((int)(cas.x + cw * 0.3f), (int)(cas.y + ch - 5), (int)(cw * 0.4f), 2, rgb(70, 46, 30));
    // glass reflection, and the hint
    DrawTriangle(Vector2{ door.x, door.y }, Vector2{ door.x, door.y + door.height * 0.6f }, Vector2{ door.x + door.width * 0.35f, door.y }, rgb(255, 255, 255, 14));
    if (hot) text("click to put in another", door.x + door.width * 0.5f, door.y + door.height - 18, 12, kAccent);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

// ── LEPPEW: a cassette player. The tape is its notes folder. ──────────────────
// Rows (VoiceManager::createRaylibScreen): 0-2 knobs, 3-8 switches, 9 change folder, 10 reload.
constexpr float LewW = 1180, LewH = 440;
void drawLeppew() {
    DrawRectangleGradientV(0, 0, (int)LewW, (int)LewH, rgb(58, 54, 50), rgb(30, 28, 26));
    // a speaker grille each side, like a tape player
    for (int s = 0; s < 2; ++s) {
        const Vector2 c{ s ? LewW - 150.f : 150.f, 236 };
        DrawCircleV(c, 118, rgb(26, 24, 22));
        for (int yy = -110; yy <= 110; yy += 9) for (int xx = -110; xx <= 110; xx += 9)
            if (xx * xx + yy * yy < 108 * 108) DrawCircleV(Vector2{ c.x + xx, c.y + yy }, 2.2f, rgb(64, 60, 56));
        DrawRing(c, 116, 122, 0, 360, 48, rgb(120, 116, 108));
    }
    text("LEPPEW", 30, 16, 30, kInk, -1);
    text("cassette sampler", 160, 26, 14, kDim, -1);
    classicSwitch(LewW - 158, 16);
    if (g->paramCount < 11) return;
    // the deck in the middle: its tape is the notes folder
    const Rectangle deck{ 300, 62, LewW - 600, 236 };
    if (cassetteDeck(deck, g->tapePath, "no notes folder", "LEPPEW  -  NOTES FOLDER", g->deckPlaying != 0)) send(9, 1.f);
    if (pillButton(Rectangle{ deck.x + deck.width * 0.5f - 60, deck.y + deck.height + 8, 120, 28 }, "RELOAD")) send(10, 1.f);
    if (g->textCount > 1) text(g->text[1], deck.x + deck.width * 0.5f, deck.y - 18, 13, kDim);
    // tone knobs over the left speaker, switches as the deck's piano keys
    const Color plate = rgb(206, 196, 170);
    const Rectangle tone{ 40, 62, 220, 100 };
    DrawRectangleRounded(tone, 0.12f, 6, Fade(plate, 0.92f));
    for (int i = 0; i < 3; ++i) control(i, Vector2{ tone.x + tone.width * (i + 0.5f) / 3.f, tone.y + 44 }, plate, 18);
    const float kw = (LewW - 80) / 6.f;
    for (int i = 3; i < 9; ++i) {
        const int k = i - 3;
        const Rectangle key{ 40 + k * kw, 356, kw - 8, 60 };
        const bool on = g->params[i].value >= 0.5f, hot = hit(key);
        const float press = on ? 4.f : 0.f;
        DrawRectangleRounded(Rectangle{ key.x, key.y + 6, key.width, key.height }, 0.1f, 6, rgb(10, 10, 10, 160));
        DrawRectangleGradientV((int)key.x, (int)(key.y + press), (int)key.width, (int)(key.height - press), hot ? rgb(222, 218, 208) : rgb(200, 196, 186), rgb(150, 146, 138));
        DrawCircleV(Vector2{ key.x + 16, key.y + press + 18 }, 6, on ? rgb(255, 80, 60) : rgb(70, 30, 26));
        text(g->params[i].label, key.x + key.width * 0.5f + 8, key.y + press + 22, 14, rgb(40, 36, 32));
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(i, on ? 0.f : 1.f);
    }
}

void drawSoundFont() {
    DrawRectangleGradientV(0, 0, (int)SfW, (int)SfH, rgb(44, 40, 36), rgb(24, 22, 20));
    text("SoundFont", 30, 16, 30, kInk, -1);
    classicSwitch(SfW - 158, 16);
    const bool none = g->textCount > 0 && std::strncmp(g->text[0], "No soundfont", 12) == 0;
    char presetCount[48]; sprintf_s(presetCount, "%d sounds in this file", g->sfCount);
    if (!none) text(presetCount, 200, 26, 15, kDim, -1);
    // Rows: 0-5 master, 6 load, 7 reload (see SoundFontEngine::createRaylibScreen)
    if (g->paramCount >= 8) {
        const bool modalNow = gSfDrop >= 0;
        if (cassetteDeck(Rectangle{ 20, 56, 300, 148 }, g->tapePath, "no soundfont: click", "SOUNDFONT  .SF2", g->deckPlaying != 0, modalNow)) send(6, 1.f);
        if (pillButton(Rectangle{ SfW - 290, 18, 110, 32 }, "Reload")) send(7, 1.f);
        const Rectangle plate{ 332, 62, SfW - 352, 136 };
        const Color pc = rgb(206, 196, 170);
        DrawRectangleRounded(plate, 0.06f, 6, pc);
        for (int i = 0; i < 6; ++i) control(i, Vector2{ plate.x + plate.width * (i + 0.5f) / 6.f, plate.y + 56 }, pc, 22);
    }

    const float rowH = 82, colW = (SfW - 50) / 2;
    if (!gSfInit) { for (int c = 0; c < 16; ++c) gSfShown[c] = (float)g->chPreset[c]; gSfInit = true; }
    {   // test hook: open a channel's list for screenshots
        static bool once = false;
        if (!once && g->sfCount > 0) { once = true; if (const char* e = std::getenv("LEPP_SF_PICKER")) gSfDrop = std::clamp(std::atoi(e), 0, 15); }
    }
    const bool modal = gSfDrop >= 0;
    for (int c = 0; c < 16; ++c) {
        const float x = 20 + (c % 2) * (colW + 10), y = 210 + (c / 2) * rowH;
        const Rectangle unit{ x, y, colW, rowH - 8 };
        DrawRectangleRounded(Rectangle{ unit.x + 2, unit.y + 3, unit.width, unit.height }, 0.1f, 6, rgb(0, 0, 0, 110));
        DrawRectangleGradientV((int)unit.x, (int)unit.y, (int)unit.width, (int)unit.height, rgb(70, 66, 60), rgb(50, 47, 43));
        const bool drums = g->chDrums[c] != 0, playing = g->playChannel == c;
        if (playing) DrawRectangleLinesEx(unit, 2.f, kLive);
        const Rectangle chBtn{ unit.x + 4, unit.y + 8, 42, 58 };
        DrawRectangleRounded(chBtn, 0.2f, 6, playing ? kLive : !modal && hit(chBtn) ? rgb(84, 80, 74) : rgb(40, 38, 35));
        char chLabel[8]; sprintf_s(chLabel, "%d", c + 1);
        text(chLabel, chBtn.x + 21, chBtn.y + 8, 24, playing ? rgb(10, 30, 20) : kInk);
        text("PLAY", chBtn.x + 21, chBtn.y + 38, 12, playing ? rgb(10, 30, 20) : kDim);
        if (!modal && hit(chBtn) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pushCmd(fxui::SfPlayChannel, c);

        // Counter: three drums in a steel frame, easing to the number
        const int preset = g->chPreset[c];
        gSfShown[c] += ((float)preset - gSfShown[c]) * 0.22f;
        if (std::fabs((float)preset - gSfShown[c]) < 0.01f) gSfShown[c] = (float)preset;
        const float v = gSfShown[c];
        const Rectangle frame{ unit.x + 50, unit.y + 11, 104, 52 };
        chromeRect(Rectangle{ frame.x - 4, frame.y - 4, frame.width + 8, frame.height + 8 }, 0.1f);
        for (int w = 0; w < 3; ++w) {
            const float place = w == 0 ? 100.f : w == 1 ? 10.f : 1.f;
            const float lower = std::fmod(v, place), pos = std::floor(v / place);
            const float roll = place > 1.f ? std::clamp(lower - (place - 1.f), 0.f, 1.f) : lower;
            numberWheel(Rectangle{ frame.x + w * 35.f, frame.y, 34, frame.height }, std::fmod(pos, 10.f) + roll);
        }

        // Name screen: click for the whole list
        const Rectangle name{ unit.x + 166, unit.y + 11, colW - 166 - 202, 52 };
        const bool hotName = !modal && hit(name);
        DrawRectangleRounded(name, 0.1f, 6, hotName ? rgb(22, 40, 30) : rgb(12, 22, 16));
        const int bank = g->chBank[c] >= 0 ? g->chBank[c] : drums ? 128 : 0;
        int found = -1;
        for (int k = 0; k < g->sfCount; ++k) if (g->sfBank[k] == bank && g->sfProg[k] == preset) { found = k; break; }
        const bool missing = !none && found < 0;
        text(found >= 0 ? g->sfName[found] : none ? "-" : "(nothing here)", name.x + 10, name.y + 8, 17, missing ? rgb(230, 150, 90) : rgb(150, 245, 190), -1);
        char sub[48];
        if (missing) sprintf_s(sub, "bank %d: not in this file", bank);
        else if (bank) sprintf_s(sub, "bank %d   click for list  v", bank);
        else sprintf_s(sub, "click for list  v");
        text(sub, name.x + 10, name.y + 31, 13, rgb(90, 150, 115), -1);
        if (hotName && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) gSfDrop = c;

        // Lever on a steel plate, pivoting on a hub: throw it up for the next sound,
        // down for the previous. It springs back through its centre, and the numbers wrap.
        const Rectangle lp{ unit.x + colW - 196, unit.y + 5, 44, 64 };
        DrawRectangleRounded(Rectangle{ lp.x + 1, lp.y + 2, lp.width, lp.height }, 0.14f, 6, rgb(0, 0, 0, 130));
        DrawRectangleGradientH((int)lp.x, (int)lp.y, (int)lp.width, (int)lp.height, rgb(196, 198, 204), rgb(118, 120, 126));
        DrawRectangleLinesEx(lp, 1.f, rgb(60, 60, 64));
        woodDot(Vector2{ lp.x + 5, lp.y + 5 }); woodDot(Vector2{ lp.x + lp.width - 5, lp.y + 5 });
        woodDot(Vector2{ lp.x + 5, lp.y + lp.height - 5 }); woodDot(Vector2{ lp.x + lp.width - 5, lp.y + lp.height - 5 });
        const Vector2 hub{ lp.x + 13, lp.y + lp.height * 0.5f };
        DrawRing(hub, 22, 24, -60, 60, 16, rgb(40, 40, 44));        // gate
        for (int k = -2; k <= 2; ++k) {
            const float ta = k * 26.f * DEG2RAD;
            DrawLineEx(Vector2{ hub.x + std::cos(ta) * 24, hub.y + std::sin(ta) * 24 }, Vector2{ hub.x + std::cos(ta) * 28, hub.y + std::sin(ta) * 28 }, 1.f, rgb(30, 30, 34));
        }
        const bool hotL = !modal && hit(lp);
        if (hotL && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            const int dir = gMouse.y < hub.y ? 1 : -1;
            pushCmd(fxui::SfPreset, c, (preset + dir + 128) % 128);
            gSfKick[c] = (float)dir; gSfVel[c] = 0.f;
        }
        if (hotL) {
            const float w = GetMouseWheelMove();
            if (w != 0.f) { const int dir = w > 0 ? 1 : -1; pushCmd(fxui::SfPreset, c, (preset + dir + 128) % 128); gSfKick[c] = (float)dir; gSfVel[c] = 0.f; }
        }
        // A damped spring: it overshoots the centre a little, like real steel.
        gSfVel[c] = (gSfVel[c] - gSfKick[c] * 0.09f) * 0.84f;
        gSfKick[c] += gSfVel[c];
        const float ang = (-gSfKick[c] * 52.f) * DEG2RAD;           // 0 = straight out from the panel
        const Vector2 tip{ hub.x + std::cos(ang) * 25.f, hub.y + std::sin(ang) * 25.f };
        const Vector2 nrm{ -std::sin(ang), std::cos(ang) };
        DrawLineEx(Vector2{ hub.x + 1, hub.y + 3 }, Vector2{ tip.x + 1, tip.y + 3 }, 5.f, rgb(0, 0, 0, 90));
        DrawTriangle(Vector2{ hub.x + nrm.x * 3.f, hub.y + nrm.y * 3.f }, Vector2{ tip.x + nrm.x * 1.6f, tip.y + nrm.y * 1.6f }, Vector2{ hub.x - nrm.x * 3.f, hub.y - nrm.y * 3.f }, rgb(150, 152, 158));
        DrawTriangle(Vector2{ hub.x - nrm.x * 3.f, hub.y - nrm.y * 3.f }, Vector2{ tip.x + nrm.x * 1.6f, tip.y + nrm.y * 1.6f }, Vector2{ tip.x - nrm.x * 1.6f, tip.y - nrm.y * 1.6f }, rgb(150, 152, 158));
        DrawLineEx(hub, tip, 1.2f, rgb(246, 246, 250));
        DrawCircleGradient(hub, 7.f, rgb(240, 240, 244), rgb(90, 90, 96));
        DrawCircleV(hub, 2.f, rgb(30, 30, 34));
        DrawCircleV(Vector2{ tip.x + 1, tip.y + 2 }, 8.f, rgb(0, 0, 0, 120));
        DrawCircleGradient(Vector2{ tip.x - 1.5f, tip.y - 2 }, 8.f, rgb(70, 66, 64), rgb(10, 9, 9));   // black bakelite knob
        DrawCircleV(Vector2{ tip.x - 3, tip.y - 3.5f }, 2.f, rgb(255, 255, 255, 170));

        // Volume, pan
        auto chSlider = [&](float yy, const char* label, float value, int id, int cmd) {
            const Rectangle r{ unit.x + colW - 116, unit.y + yy, 56, 7 };
            text(label, r.x - 28, r.y - 5, 12, kDim, -1);
            DrawRectangleRounded(r, 0.5f, 4, rgb(16, 15, 14));
            if (cmd == fxui::SfVolume) DrawRectangleRounded(Rectangle{ r.x, r.y, r.width * value, r.height }, 0.5f, 4, g->chMute[c] ? rgb(90, 80, 70) : kAccent);
            else DrawLineEx(Vector2{ r.x + r.width * 0.5f, r.y - 2 }, Vector2{ r.x + r.width * 0.5f, r.y + 9 }, 1.f, rgb(150, 146, 136));
            DrawCircleGradient(Vector2{ r.x + r.width * value, r.y + 3.5f }, 7, rgb(240, 240, 236), rgb(130, 130, 128));
            if (!modal && hit(Rectangle{ r.x - 8, r.y - 8, r.width + 16, r.height + 16 }) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) gSfDragVol = id;
            if (gSfDragVol == id) {
                if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) pushCmd(cmd, c, 0, std::clamp((gMouse.x - r.x) / r.width, 0.f, 1.f));
                else gSfDragVol = -1;
            }
        };
        chSlider(20, "VOL", g->chVol[c], c, fxui::SfVolume);
        chSlider(48, "PAN", g->chPan[c], c + 100, fxui::SfPan);

        // Mute + drum bank
        const Rectangle mute{ unit.x + colW - 50, unit.y + 8, 40, 26 };
        DrawRectangleRounded(mute, 0.25f, 6, g->chMute[c] ? rgb(220, 70, 50) : !modal && hit(mute) ? rgb(84, 80, 74) : rgb(40, 38, 35));
        text("M", mute.x + 20, mute.y + 4, 16, kInk);
        if (!modal && hit(mute) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pushCmd(fxui::SfMute, c, g->chMute[c] ? 0 : 1);
        const Rectangle dr{ unit.x + colW - 50, unit.y + 40, 40, 26 };
        DrawRectangleRounded(dr, 0.25f, 6, drums ? kAccent : !modal && hit(dr) ? rgb(84, 80, 74) : rgb(40, 38, 35));
        text("DR", dr.x + 20, dr.y + 5, 14, drums ? rgb(30, 20, 8) : kInk);
        if (!modal && hit(dr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) pushCmd(fxui::SfDrums, c, drums ? 0 : 1);
    }

    // The list of every sound
    if (gSfDrop >= 0) {
        DrawRectangle(0, 0, (int)SfW, (int)SfH, rgb(0, 0, 0, 170));
        const Rectangle box{ 30, 40, SfW - 60, SfH - 80 };
        DrawRectangleRounded(box, 0.02f, 6, rgb(30, 28, 26));
        DrawRectangleRoundedLinesEx(box, 0.02f, 6, 2.f, kAccent);
        const bool dropDrums = g->chDrums[gSfDrop] != 0;
        char title[48]; sprintf_s(title, "Channel %d: pick a %s", gSfDrop + 1, dropDrums ? "drum kit" : "sound");
        text(title, box.x + 20, box.y + 12, 22, kAccent, -1);
        (void)dropDrums;
        static int scroll = 0;
        const int cols = 4, rowsVis = 32, rowsAll = (g->sfCount + cols - 1) / cols;
        scroll = std::clamp(scroll - (int)GetMouseWheelMove() * 3, 0, std::max(0, rowsAll - rowsVis));
        char info[64]; sprintf_s(info, "%d sounds in this file%s", g->sfCount, rowsAll > rowsVis ? "   (scroll for more)" : "");
        text(info, box.x + box.width - 20, box.y + 18, 14, kDim, 1);
        const float cellW = (box.width - 30) / cols, cellH = (box.height - 56) / rowsVis;
        const int curBank = g->chBank[gSfDrop] >= 0 ? g->chBank[gSfDrop] : g->chDrums[gSfDrop] ? 128 : 0;
        bool chose = false;
        for (int k = scroll * cols; k < g->sfCount && k < (scroll + rowsVis) * cols; ++k) {
            const int row = k / cols - scroll, col = k % cols;
            const Rectangle r{ box.x + 15 + col * cellW, box.y + 48 + row * cellH, cellW - 6, cellH - 1 };
            const bool cur = g->sfBank[k] == curBank && g->sfProg[k] == g->chPreset[gSfDrop], hot = hit(r);
            if (cur || hot) DrawRectangleRec(r, cur ? kAccent : rgb(70, 66, 60));
            char line[48];
            if (g->sfBank[k]) sprintf_s(line, "%3d:%-3d %s", g->sfBank[k], g->sfProg[k], g->sfName[k]);
            else sprintf_s(line, "%3d  %s", g->sfProg[k], g->sfName[k]);
            text(line, r.x + 6, r.y + 1, 15, cur ? rgb(24, 18, 10) : g->sfBank[k] == 128 ? rgb(240, 200, 120) : kInk, -1);
            if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { pushCmd(fxui::SfPick, gSfDrop, g->sfBank[k] * 128 + g->sfProg[k]); chose = true; }
        }
        if (g->sfCount == 0) text("This file has no sounds (or none is loaded).", box.x + box.width * 0.5f, box.y + box.height * 0.5f, 18, kDim);
        if (chose || (!hit(box) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) || IsKeyPressed(KEY_ESCAPE)) gSfDrop = -1;
    }
}

// ── The sound card input ────────────────────────────────────────────────────
constexpr float CardW = 1300, CardH = 880;
bool gCardList = false;
float gCardRaw = -99.f, gCardOut = -99.f;

void cardMeter(Rectangle r, const char* name, float db) {
    DrawRectangleRounded(r, 0.3f, 4, rgb(10, 10, 12));
    const int cells = 48;
    for (int k = 0; k < cells; ++k) {
        const float cdb = -60.f + 60.f * (k + 1) / cells;
        const Color c = cdb > -1.f ? rgb(240, 60, 50) : cdb > -6.f ? rgb(236, 200, 60) : kLive;
        DrawRectangle((int)(r.x + 3 + k * (r.width - 6) / cells), (int)r.y + 3, (int)((r.width - 6) / cells) - 1, (int)r.height - 6, cdb <= db ? c : Fade(c, 0.09f));
    }
    text(name, r.x - 8, r.y, 16, kInk, 1);
    char b[24]; sprintf_s(b, "%.1f dB", db < -59.f ? -99.f : db);
    text(b, r.x + r.width + 8, r.y, 16, db > -1.f ? rgb(240, 90, 80) : kInk, -1);
}

void drawSoundCard() {
    DrawRectangleGradientV(0, 0, (int)CardW, (int)CardH, rgb(36, 34, 32), rgb(20, 19, 18));
    text("Sound Card Input", 26, 14, 28, kInk, -1);
    text("Your guitar through WASAPI", 290, 24, 16, kDim, -1);
    classicSwitch(CardW - 158, 14);
    if (g->paramCount < 11) return;
    const bool modal = gCardList;
    const char* hint = "Point at a setting to see what it does.";
    auto rowLabel = [&](float y, const char* label, const char* help, Rectangle area) {
        text(label, 40, y + 7, 17, kInk, -1);
        if (hit(area) && !modal) hint = help;
    };
    auto cycleParam = [&](Rectangle r, int i) {   // click: next value, right-click: previous
        const fxui::Param& p = g->params[i];
        const int n = std::max<int>(1, p.optionCount), cur = std::clamp((int)std::lround(p.value), 0, n - 1);
        char b[32]; sprintf_s(b, "%s", p.options[cur]);
        const bool hot = !modal && hit(r);
        if (pillButton(r, b) && !modal) send(i, (float)((cur + 1) % n));
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) send(i, (float)((cur + n - 1) % n));
    };
    auto onOff = [&](Rectangle r, int i, const char* on, const char* off) {
        const bool v = g->params[i].value >= 0.5f;
        if (pillButton(r, v ? on : off, v, kLive) && !modal) send(i, v ? 0.f : 1.f);
    };
    auto stepper = [&](float x, float y, int i, float step, const char* value) {
        if (pillButton(Rectangle{ x, y, 34, 32 }, "-") && !modal) send(i, g->params[i].value - step);
        text(value, x + 95, y + 7, 17, kInk);
        if (pillButton(Rectangle{ x + 156, y, 34, 32 }, "+") && !modal) send(i, g->params[i].value + step);
    };

    // Settings
    const Rectangle left{ 20, 58, 650, 452 };
    DrawRectangleRounded(left, 0.03f, 6, rgb(46, 43, 40));
    const float cx = 200; float y = 72; const float rowStep = 46;
    auto area = [&](float yy) { return Rectangle{ left.x, yy - 4, left.width, rowStep }; };
    rowLabel(y, "Device", "Which input to capture. Pick the UGM192 here. Press Apply to use it.", area(y));
    std::string dev = "(none)";
    for (int i = 0; i < g->textCount; ++i) if (g->deviceIndex[i] == g->textSelected) dev = g->text[i];
    if (dev.size() > 46) dev = dev.substr(0, 45) + "...";
    if (pillButton(Rectangle{ cx, y, 454, 32 }, dev.c_str()) && !modal) { gCardList = true; pushCmd(fxui::ScRefresh); }
    y += rowStep;
    rowLabel(y, "Sample rate", "Device = the rate set in the driver panel, no conversion. A number forces that rate.", area(y));
    cycleParam(Rectangle{ cx, y, 180, 32 }, 0);
    y += rowStep;
    rowLabel(y, "Buffer", "Frames per period. Auto = the device minimum. Smaller = less delay, more risk of dropouts.", area(y));
    cycleParam(Rectangle{ cx, y, 180, 32 }, 1);
    y += rowStep;
    rowLabel(y, "Input channel", "Which input carries the guitar. Auto picks the louder one. Mix averages them and adds noise.", area(y));
    cycleParam(Rectangle{ cx, y, 180, 32 }, 2);
    y += rowStep;
    rowLabel(y, "Mode", "Exclusive: lowest latency, no Windows mixer. RAW: asks Windows to skip its effects in shared mode.", area(y));
    onOff(Rectangle{ cx, y, 180, 32 }, 3, "Exclusive", "Shared");
    onOff(Rectangle{ cx + 190, y, 120, 32 }, 4, "RAW on", "RAW off");
    y += rowStep;
    rowLabel(y, "Converter", "Rate and clock bridge to the engine. Quality 6 has the least delay, 24 is the cleanest.", area(y));
    cycleParam(Rectangle{ cx, y, 90, 32 }, 5);
    onOff(Rectangle{ cx + 100, y, 230, 32 }, 6, "Drift: always correct", "Drift: auto (copy if ok)");
    y += rowStep;
    rowLabel(y, "Jitter margin", "Extra buffered audio between capture and output. Raise it if you see gaps.", area(y));
    const auto byLabel = [&](const char* name) { for (int i = 0; i < g->paramCount && i < fxui::kMaxParams; ++i) if (std::strcmp(g->params[i].label, name) == 0) return i; return -1; };
    const int iHand = byLabel("In hand"), iMargin = byLabel("Margin"), iCap = byLabel("Cap"), iTrim = byLabel("TRIM");
    if (iMargin >= 0) { char b[24]; sprintf_s(b, "%.1f ms", g->params[iMargin].value); stepper(cx, y, iMargin, 0.5f, b); }
    if (iHand >= 0) { char b[24]; sprintf_s(b, "%.2f packets", g->params[iHand].value); stepper(cx + 250, y, iHand, 0.25f, b); }
    y += rowStep;
    rowLabel(y, "Latency cap", "Most samples buffered before the bus skips ahead with a crossfade. Auto = 2x the target.", area(y));
    if (iCap >= 0) { char b[24]; if (g->params[iCap].value < 1.f) sprintf_s(b, "Auto"); else sprintf_s(b, "%.0f", g->params[iCap].value); stepper(cx, y, iCap, 256.f, b); }
    text(hint, 40, left.y + left.height - 28, 15, kAccent, -1);

    // Level
    const Rectangle right{ 684, 58, 596, 452 };
    DrawRectangleRounded(right, 0.03f, 6, rgb(206, 196, 170));
    text("INPUT LEVEL", right.x + right.width * 0.5f, right.y + 14, 18, rgb(70, 50, 25));
    gCardRaw = std::max(20.f * std::log10(std::max(g->meterIn, 1e-6f)), gCardRaw - 0.6f);
    gCardOut = std::max(20.f * std::log10(std::max(g->meterOut, 1e-6f)), gCardOut - 0.6f);
    DrawRectangleRounded(Rectangle{ right.x + 14, right.y + 46, right.width - 28, 96 }, 0.1f, 6, rgb(30, 28, 26));
    cardMeter(Rectangle{ right.x + 80, right.y + 62, 400, 24 }, "IN", gCardRaw);
    cardMeter(Rectangle{ right.x + 80, right.y + 102, 400, 24 }, "OUT", gCardOut);
    text("Dig in hard: IN should peak around -12 to -6 dB.  Set it with the gain knob on the UGM first.", right.x + right.width * 0.5f, right.y + 156, 15, rgb(70, 50, 25));
    if (iTrim >= 0) knob(iTrim, Vector2{ right.x + right.width * 0.5f, right.y + 250 }, 44, rgb(206, 196, 170), false);
    if (iTrim >= 0) { char b[24]; sprintf_s(b, "%+.1f dB", g->params[iTrim].value); text(b, right.x + right.width * 0.5f, right.y + 322, 20, rgb(50, 34, 16)); }
    const Rectangle apply{ right.x + 120, right.y + 366, right.width - 240, 48 };
    DrawRectangleRounded(Rectangle{ apply.x, apply.y + 3, apply.width, apply.height }, 0.3f, 8, rgb(0, 0, 0, 120));
    DrawRectangleRounded(apply, 0.3f, 8, !modal && hit(apply) ? rgb(50, 170, 100) : rgb(36, 136, 80));
    text("APPLY & RESTART", apply.x + apply.width * 0.5f, apply.y + 13, 22, WHITE);
    if (!modal && hit(apply) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { const int iApply = byLabel("Apply"); if (iApply >= 0) send(iApply, 1.f); }
    text("Trim and channel change live. The rest needs Apply.", right.x + right.width * 0.5f, right.y + 422, 15, rgb(70, 50, 25));

    // Status
    const Rectangle st{ 20, 520, CardW - 40, 104 };
    DrawRectangleRounded(st, 0.06f, 6, rgb(10, 16, 13));
    for (int i = 0; i < 4; ++i) text(g->status[i], st.x + 14, st.y + 8 + i * 22, 16, g->statusBad[i] ? rgb(244, 160, 110) : rgb(140, 232, 170), -1);
    if (pillButton(Rectangle{ st.x + st.width - 86, st.y + 8, 74, 28 }, "Reset") && !modal) pushCmd(fxui::ScResetStats);

    // Waveform
    const Rectangle wave{ 20, 632, CardW - 40, 124 };
    DrawRectangleGradientV((int)wave.x, (int)wave.y, (int)wave.width, (int)wave.height, rgb(8, 22, 18), rgb(2, 10, 8));
    DrawLineEx(Vector2{ wave.x, wave.y + wave.height * 0.5f }, Vector2{ wave.x + wave.width, wave.y + wave.height * 0.5f }, 1.f, rgb(40, 90, 70, 150));
    Vector2 prev{};
    for (int i = 0; i < fxui::kScopePoints; ++i) {
        const Vector2 p{ wave.x + wave.width * i / (fxui::kScopePoints - 1), wave.y + wave.height * 0.5f - std::clamp(g->scope[i], -1.f, 1.f) * wave.height * 0.47f };
        if (i) DrawLineEx(prev, p, 1.8f, rgb(140, 255, 200));
        prev = p;
    }
    if (pillButton(Rectangle{ wave.x + wave.width - 96, wave.y + 8, 86, 28 }, g->tunePaused ? "Resume" : "Pause", g->tunePaused != 0) && !modal) pushCmd(fxui::ScPause);
    char a4[24]; sprintf_s(a4, "A4 = %d Hz", g->tuneA4);
    if (pillButton(Rectangle{ wave.x + wave.width - 218, wave.y + 8, 114, 28 }, a4) && !modal) pushCmd(fxui::ScA4);

    // Tuner
    const Rectangle tn{ 20, 764, CardW - 40, 100 };
    DrawRectangleRounded(tn, 0.08f, 6, rgb(14, 13, 12));
    if (!g->tuneHave) text("TUNER: play a note", tn.x + 20, tn.y + 36, 22, kDim, -1);
    else {
        text(g->tuneNote, tn.x + 24, tn.y + 18, 54, kInk, -1);
        char hz[32]; sprintf_s(hz, "%.2f Hz", g->tuneHz);
        text(hz, tn.x + 160, tn.y + 40, 18, kDim, -1);
        const float absC = std::fabs(g->tuneCents);
        const Color nc = absC < 5.f ? kLive : absC < 15.f ? rgb(236, 210, 60) : rgb(236, 80, 70);
        const Rectangle bar{ tn.x + 310, tn.y + 54, tn.width - 340, 14 };
        DrawRectangleRounded(bar, 0.5f, 4, rgb(36, 34, 32));
        const float mid = bar.x + bar.width * 0.5f;
        DrawLineEx(Vector2{ mid, bar.y - 8 }, Vector2{ mid, bar.y + bar.height + 8 }, 2.f, kInk);
        DrawCircleV(Vector2{ mid + std::clamp(g->tuneCents, -50.f, 50.f) / 50.f * (bar.width * 0.5f - 8), bar.y + 7 }, 11, nc);
        char c[32]; sprintf_s(c, "%+.0f cents", g->tuneCents);
        text(c, bar.x, bar.y - 30, 18, nc, -1);
        text(absC < 5.f ? "IN TUNE" : g->tuneCents > 0 ? "SHARP: tune down" : "FLAT: tune up", bar.x + bar.width, bar.y - 30, 18, nc, 1);
    }

    // Device list on top of everything
    if (gCardList) {
        DrawRectangle(0, 0, (int)CardW, (int)CardH, rgb(0, 0, 0, 150));
        const float rowH = 40, h = std::max(1, g->textCount) * rowH + 54;
        const Rectangle box{ 190, 92, 760, h };
        DrawRectangleRounded(box, 0.03f, 6, rgb(30, 28, 26));
        DrawRectangleRoundedLinesEx(box, 0.03f, 6, 2.f, kAccent);
        text("Choose the input device, then press Apply", box.x + 18, box.y + 14, 18, kAccent, -1);
        bool done = false;
        for (int i = 0; i < g->textCount; ++i) {
            const Rectangle r{ box.x + 10, box.y + 46 + i * rowH, box.width - 20, rowH - 4 };
            const bool cur = g->deviceIndex[i] == g->textSelected, hot = hit(r);
            if (cur || hot) DrawRectangleRounded(r, 0.2f, 4, cur ? kAccent : rgb(70, 66, 60));
            text(g->text[i], r.x + 12, r.y + 9, 17, cur ? rgb(24, 18, 10) : kInk, -1);
            if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { pushCmd(fxui::ScDevice, g->deviceIndex[i]); done = true; }
        }
        if (g->textCount == 0) text("No input devices found.", box.x + 18, box.y + 50, 18, kInk, -1);
        if (done || (!hit(box) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) || IsKeyPressed(KEY_ESCAPE)) gCardList = false;
    }
}

// ── Live input scope ────────────────────────────────────────────────────────
void drawScope() {
    ClearBackground(rgb(12, 16, 18));
    text("LIVE INPUT", 30, 18, 26, kInk, -1);
    classicSwitch(ScopeW - 158, 14);
    const Rectangle r{ 30, 64, ScopeW - 130, ScopeH - 94 };
    DrawRectangleGradientV((int)r.x, (int)r.y, (int)r.width, (int)r.height, rgb(8, 24, 20), rgb(2, 10, 8));
    for (int k = 1; k < 8; ++k) DrawLineEx(Vector2{ r.x + r.width * k / 8.f, r.y }, Vector2{ r.x + r.width * k / 8.f, r.y + r.height }, 1.f, rgb(40, 90, 70, 70));
    for (int k = 1; k < 4; ++k) DrawLineEx(Vector2{ r.x, r.y + r.height * k / 4.f }, Vector2{ r.x + r.width, r.y + r.height * k / 4.f }, 1.f, rgb(40, 90, 70, k == 2 ? 170 : 70));
    Vector2 prev{};
    for (int i = 0; i < fxui::kScopePoints; ++i) {
        const Vector2 p{ r.x + r.width * i / (fxui::kScopePoints - 1), r.y + r.height * 0.5f - std::clamp(g->scope[i], -1.f, 1.f) * r.height * 0.48f };
        if (i) { DrawLineEx(prev, p, 5.f, rgb(80, 255, 170, 40)); DrawLineEx(prev, p, 2.f, rgb(140, 255, 200)); }
        prev = p;
    }
    const float t = std::clamp((20.f * std::log10(std::max(1e-5f, g->meterIn)) + 60.f) / 60.f, 0.f, 1.f);
    const Rectangle bar{ ScopeW - 80, 64, 40, ScopeH - 94 };
    DrawRectangleRec(bar, rgb(10, 10, 12));
    for (int s = 0; s < 40; ++s) {
        const float st = (s + 1) / 40.f;
        const Color c = st > 0.92f ? rgb(255, 40, 30) : st > 0.75f ? rgb(255, 200, 40) : rgb(60, 230, 110);
        DrawRectangle((int)bar.x + 3, (int)(bar.y + bar.height - st * bar.height + 1), 34, (int)(bar.height / 40 - 2), st <= t ? c : Fade(c, 0.1f));
    }
}

// ── Anything else: its parameter table ──────────────────────────────────────
float gPanelH = PanelH;
void drawPanel() {
    ClearBackground(rgb(32, 30, 28));
    text(g->title, 30, 18, 28, kInk, -1);
    if (g->textCount > 0) text(g->text[0], 300, 26, 17, kAccent, -1);
    classicSwitch(PanelW - 158, 14);
    if (g->meterIn > 0.f || g->meterOut > 0.f) {
        vuMeter(Rectangle{ PanelW - 400, 8, 100, 46 }, "IN", g->meterIn);
        vuMeter(Rectangle{ PanelW - 290, 8, 100, 46 }, "OUT", g->meterOut);
    }
    drawParamCards(Rectangle{ 10, 68, PanelW - 20, gPanelH - 90 });
}
