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

void pushCmd(int kind, int a = 0, int b = 0, float f = 0.f) {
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

bool pillButton(Rectangle r, const char* label, bool lit = false, Color litColor = rgb(245, 170, 60)) {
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

// ── The MIDI deck: a file plays this engine, no input needed ───────────────
void drawMidiDeck(Rectangle r) {
    DrawRectangleRec(r, rgb(22, 23, 27));
    DrawRectangle((int)r.x, (int)r.y, (int)r.width, 1, rgb(70, 72, 80));
    const float y = r.y + 10, h = r.height - 20;
    text("MIDI", r.x + 16, y + 7, 16, rgb(190, 192, 200), -1);
    float x = r.x + 66;
    if (pillButton(Rectangle{ x, y, 92, h }, "LOAD")) pushCmd(fxui::DeckLoad);
    x += 100;
    const bool have = g->deckNotes > 0;
    if (pillButton(Rectangle{ x, y, 92, h }, g->deckPlaying ? "PAUSE" : "PLAY", g->deckPlaying, rgb(90, 210, 120)) && have) pushCmd(fxui::DeckPlay);
    x += 100;
    if (pillButton(Rectangle{ x, y, 76, h }, "STOP") && have) pushCmd(fxui::DeckStop);
    x += 84;
    if (pillButton(Rectangle{ x, y, 76, h }, "LOOP", g->deckLoop != 0)) pushCmd(fxui::DeckLoop);
    x += 92;
    const float barW = std::max(40.f, r.x + r.width - 16 - x);
    const float frac = g->deckLen > 0.f ? std::clamp(g->deckPos / g->deckLen, 0.f, 1.f) : 0.f;
    DrawRectangleRec(Rectangle{ x, y + h - 7, barW, 5 }, rgb(48, 50, 58));
    DrawRectangleRec(Rectangle{ x, y + h - 7, barW * frac, 5 }, rgb(90, 210, 120));
    char line[160];
    if (g->deckFile[0] == 0) sprintf_s(line, "No file loaded");
    else if (!have) sprintf_s(line, "%s", g->deckFile);
    else sprintf_s(line, "%s   %d notes   %d:%02d / %d:%02d", g->deckFile, g->deckNotes, (int)g->deckPos / 60, (int)g->deckPos % 60, (int)g->deckLen / 60, (int)g->deckLen % 60);
    BeginScissorMode((int)(x * gCam.zoom + gCam.offset.x), (int)(r.y * gCam.zoom + gCam.offset.y), (int)(barW * gCam.zoom), (int)(r.height * gCam.zoom));
    text(line, x, y, 14, rgb(170, 172, 180), -1);
    EndScissorMode();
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

const float kNutX = 270, kBridgeX = 1250, kScale = kBridgeX - kNutX, kCy = 270;
float gtrFretX(float n) { return kNutX + kScale * (1.f - std::pow(2.f, -n / 12.f)); }
float gtrHalfNeck(float x) { return 30.f + 11.f * (x - kNutX) / kScale; }
float gtrStringY(int s, float x) {   // low E nearest the player, at the bottom
    return kCy + (24.f + 16.f * (x - kNutX) / kScale) * (1.f - 2.f * s / 5.f);
}

Baked gBody, gBoard, gShadow;
void bakeGuitar() {
    if (gBody.tex.id) return;
    // A superstrat: deep double cutaway, sharp horns, the longer one on the bass side.
    const std::vector<Vector2> bodyOut = smoothLoop({
        {1012,226},{968,190},{934,136},{906,82},{936,84},{1000,118},{1064,150},{1120,150},{1190,92},{1290,48},{1390,70},{1450,160},{1466,270},
        {1450,380},{1390,470},{1290,496},{1190,470},{1110,420},{1040,426},{960,472},{872,502},{820,500},{850,440},{906,386},{968,348},{1012,314} }, 8);
    gBody = bakeShape(bodyOut, [](const ShadeIn& s) {
        const float t = std::clamp(s.d / 105.f, 0.f, 1.f);
        const Color a = rgb(10, 5, 4), b = rgb(84, 14, 10), c = rgb(186, 62, 18), e = rgb(236, 142, 44);
        Color col = t < 0.3f ? mix(a, b, t / 0.3f) : t < 0.65f ? mix(b, c, (t - 0.3f) / 0.35f) : mix(c, e, (t - 0.65f) / 0.35f);
        // flame maple top: broad ripples across the grain
        const float warp = wobble(s.x * 0.012f, s.y * 0.03f) * 1.6f;
        const float flame = 0.5f + 0.5f * std::sin(s.x * 0.17f + s.y * 0.02f + warp * 2.f);
        const float strength = 0.45f + 0.55f * wobble(s.x * 0.01f + 7.f, s.y * 0.02f);
        col = lit(col, -(1.f - flame) * 0.13f * strength);
        col = lit(col, bevel(s, 30.f, 0.40f));     // the rolled contour of a superstrat edge
        const float gx = (s.x - 1300) / 90.f, gy = (s.y - 118 - (s.x - 1300) * 0.25f) / 22.f;
        col = lit(col, 0.22f * std::exp(-(gx * gx + gy * gy)));
        if (s.d < 2.0f) col = lit(col, -0.5f);
        return col;
    });
    gShadow = gBody;
    const float endX = gtrFretX(24) + 8;
    gBoard = bakeShape({ {kNutX, kCy - gtrHalfNeck(kNutX)}, {endX, kCy - gtrHalfNeck(endX)}, {endX, kCy + gtrHalfNeck(endX)}, {kNutX, kCy + gtrHalfNeck(kNutX)} }, [](const ShadeIn& s) {
        const float streak = wobble(s.x * 0.012f, s.y * 0.55f) * 0.6f + wobble(s.x * 0.05f, s.y * 1.3f) * 0.4f;
        Color c = mix(rgb(24, 13, 9), rgb(66, 38, 24), streak);
        const float across = (s.y - kCy) / gtrHalfNeck(s.x);          // the board is slightly round
        c = lit(c, -across * across * 0.25f);
        return lit(c, bevel(s, 3.f, 0.25f));
    });
}

void chromeRect(Rectangle r, float round) {
    DrawRectangleRounded(Rectangle{ r.x + 1, r.y + 2, r.width, r.height }, round, 6, rgb(0, 0, 0, 110));
    DrawRectangleRounded(r, round, 6, rgb(150, 152, 158));
    DrawRectangleRounded(Rectangle{ r.x + 1, r.y + 1, r.width - 2, r.height * 0.45f }, round, 6, rgb(232, 234, 238));
}
void woodDot(Vector2 c) { DrawCircleGradient(c, 2.2f, rgb(220, 220, 226), rgb(90, 90, 96)); }
void hexBolt(Vector2 c, float r) {
    DrawCircleGradient(c, r, rgb(226, 226, 232), rgb(110, 110, 116));
    DrawPoly(c, 6, r * 0.5f, 0, rgb(30, 30, 34));
}
void humbucker(float x) {
    DrawRectangleRounded(Rectangle{ x - 25, kCy - 52, 50, 104 }, 0.14f, 6, rgb(16, 16, 18));   // ring
    DrawRectangleRounded(Rectangle{ x - 19, kCy - 46, 38, 92 }, 0.14f, 6, rgb(32, 32, 35));
    DrawRectangleRounded(Rectangle{ x - 17, kCy - 44, 16, 88 }, 0.3f, 6, rgb(44, 44, 48));
    DrawRectangleRounded(Rectangle{ x + 1, kCy - 44, 16, 88 }, 0.3f, 6, rgb(44, 44, 48));
    for (int s = 0; s < 6; ++s) {
        const float y = gtrStringY(s, x);
        DrawCircleGradient(Vector2{ x - 9, y }, 3.f, rgb(226, 226, 232), rgb(110, 110, 116));
        DrawPoly(Vector2{ x + 9, y }, 6, 2.6f, 0, rgb(170, 170, 176));
    }
}

float gArmAngle = 0.f;       // semitones the bar is pushed: < 0 dive, > 0 pull
bool  gArmDrag = false;
float gArmStartY = 0.f, gArmBase[6] = {};

void drawGuitar() {
    bakeGuitar();
    DrawRectangleGradientV(0, 0, (int)GuitarW, 540, rgb(36, 34, 34), rgb(18, 17, 17));
    DrawRectangle(0, 540, (int)GuitarW, (int)GuitarH - 540, rgb(16, 15, 15));
    const float cy = kCy, nutX = kNutX, bridgeX = kBridgeX;
    auto fretX = gtrFretX;
    const int strings = 6;
    auto stringY = gtrStringY;

    DrawTexture(gShadow.tex, (int)gShadow.pos.x + 9, (int)gShadow.pos.y + 13, rgb(0, 0, 0, 110));
    DrawTexture(gBody.tex, (int)gBody.pos.x, (int)gBody.pos.y, WHITE);

    // The route the floating bridge sits in
    DrawRectangleRounded(Rectangle{ 1222, cy - 62, 112, 124 }, 0.1f, 6, rgb(8, 6, 6));

    const float endX = fretX(24) + 8;
    DrawTriangle(Vector2{ nutX, cy - gtrHalfNeck(nutX) - 3 }, Vector2{ nutX, cy + gtrHalfNeck(nutX) + 3 }, Vector2{ endX + 4, cy + gtrHalfNeck(endX) + 3 }, rgb(150, 112, 70));
    DrawTriangle(Vector2{ nutX, cy - gtrHalfNeck(nutX) - 3 }, Vector2{ endX + 4, cy + gtrHalfNeck(endX) + 3 }, Vector2{ endX + 4, cy - gtrHalfNeck(endX) - 3 }, rgb(176, 136, 88));
    DrawTexture(gBoard.tex, (int)gBoard.pos.x, (int)gBoard.pos.y, WHITE);

    auto pearl = [](Vector2 c) { DrawCircleGradient(c, 5.f, rgb(255, 252, 240), rgb(196, 188, 168)); };
    for (int n : { 3, 5, 7, 9, 15, 17, 19, 21 }) pearl(Vector2{ (fretX((float)n - 1) + fretX((float)n)) * 0.5f, cy });
    for (int n : { 12, 24 }) {
        const float x = (fretX((float)n - 1) + fretX((float)n)) * 0.5f;
        pearl(Vector2{ x, cy - 15 }); pearl(Vector2{ x, cy + 15 });
    }
    for (int n = 1; n <= 24; ++n) {
        const float x = fretX((float)n), h = gtrHalfNeck(x);
        DrawLineEx(Vector2{ x + 1.8f, cy - h }, Vector2{ x + 1.8f, cy + h }, 2.f, rgb(10, 6, 4, 150));
        DrawLineEx(Vector2{ x, cy - h }, Vector2{ x, cy + h }, 2.4f, rgb(176, 176, 182));
        DrawLineEx(Vector2{ x - 0.4f, cy - h }, Vector2{ x - 0.4f, cy + h }, 0.9f, rgb(244, 244, 248));
    }

    humbucker(1042);
    // Single coil in the middle
    DrawRectangleRounded(Rectangle{ 1102, cy - 46, 22, 92 }, 0.45f, 6, rgb(20, 20, 22));
    for (int s = 0; s < strings; ++s) DrawCircleGradient(Vector2{ 1113, stringY(s, 1113) }, 2.8f, rgb(214, 214, 220), rgb(100, 100, 106));
    humbucker(1186);

    // Volume, tone, 5-way switch on the treble side
    for (Vector2 c : { Vector2{ 1394, 172 }, Vector2{ 1420, 236 } }) {
        DrawCircleV(Vector2{ c.x + 2, c.y + 3 }, 15, rgb(0, 0, 0, 110));
        DrawCircleGradient(c, 15, rgb(58, 58, 62), rgb(14, 14, 16));
        for (int k = 0; k < 36; ++k) {
            const float a = k * 10.f * DEG2RAD;
            DrawLineEx(Vector2{ c.x + std::cos(a) * 12.5f, c.y + std::sin(a) * 12.5f }, Vector2{ c.x + std::cos(a) * 15, c.y + std::sin(a) * 15 }, 0.8f, rgb(100, 100, 104));
        }
        DrawCircleGradient(Vector2{ c.x - 2, c.y - 3 }, 8, rgb(96, 96, 100), rgb(40, 40, 44));
    }
    DrawRectangleRounded(Rectangle{ 1250, 128, 44, 9 }, 0.5f, 4, rgb(16, 16, 18));
    DrawRectangleRounded(Rectangle{ 1266, 121, 10, 22 }, 0.5f, 4, rgb(236, 232, 218));

    // Floyd Rose: knife-edge posts, six locking saddles, clamp bolts, fine tuners at the back
    const float tiltX = -gArmAngle * 0.9f;
    DrawRectangleRounded(Rectangle{ 1237 + tiltX, cy - 52, 84, 108 }, 0.06f, 6, rgb(0, 0, 0, 110));
    DrawRectangleGradientV((int)(1236 + tiltX), (int)cy - 54, 84, 108, rgb(214, 216, 222), rgb(132, 134, 140));
    for (float y : { cy - 60.f, cy + 60.f }) hexBolt(Vector2{ 1238, y }, 7.f);
    for (int s = 0; s < strings; ++s) {
        const float y = stringY(s, bridgeX);
        chromeRect(Rectangle{ bridgeX + tiltX - 6, y - 7, 44, 14 }, 0.2f);
        hexBolt(Vector2{ bridgeX + tiltX + 26, y }, 4.2f);                      // string lock
        DrawLineEx(Vector2{ bridgeX + tiltX + 38, y }, Vector2{ bridgeX + tiltX + 52, y }, 3.f, rgb(190, 190, 196));
        DrawCircleGradient(Vector2{ bridgeX + tiltX + 60, y }, 6.5f, rgb(246, 246, 250), rgb(130, 130, 136));   // fine tuner
        DrawCircleLinesV(Vector2{ bridgeX + tiltX + 60, y }, 6.5f, rgb(80, 80, 86));
    }

    // Strings
    for (int s = 0; s < strings; ++s) {
        const fxui::LiveString* l = s < g->stringCount ? &g->strings[s] : nullptr;
        const bool ringing = l && l->active;
        const float level = l ? std::clamp(l->level * 2.2f, 0.f, 1.f) : 0.f;
        const float open = (l && l->openHz > 0) ? l->openHz : kOpenHz[s];
        const float pressed = (ringing && l->hz > 0) ? 12.f * std::log2(l->hz / open) - gArmAngle : 0.f;
        const float fret = std::clamp(pressed, 0.f, 24.f);
        const float stopX = fret > 0.3f ? fretX(fret) : nutX;
        const float thick = 2.5f - s * 0.28f;
        const Color wire = s < 3 ? rgb(196, 172, 128) : rgb(226, 228, 234);
        auto stringLine = [&](Vector2 a, Vector2 b) {
            DrawLineEx(Vector2{ a.x + 0.8f, a.y + 3 }, Vector2{ b.x + 0.8f, b.y + 3 }, thick, rgb(0, 0, 0, 60));
            DrawLineEx(a, b, thick, wire);
        };
        if (stopX > nutX) stringLine(Vector2{ nutX, stringY(s, nutX) }, Vector2{ stopX, stringY(s, stopX) });
        const float amp = ringing ? level * (7.5f - s * 0.7f) : 0.f;
        const Vector2 a{ stopX, stringY(s, stopX) }, b{ bridgeX + tiltX + 22, stringY(s, bridgeX) };
        if (amp > 0.2f) {
            const int seg = 28;
            Vector2 pu0 = a, pd0 = a;
            for (int k = 1; k <= seg; ++k) {
                const float u = (float)k / seg, x = stopX + (b.x - stopX) * u, y = stringY(s, x), w = amp * std::sin(3.14159f * u);
                const Vector2 pu1{ x, y - w }, pd1{ x, y + w };
                const Color band = ColorAlpha(wire, 0.30f);
                DrawTriangle(pu0, pd0, pd1, band);
                DrawTriangle(pu0, pd1, pu1, band);
                DrawLineEx(pu0, pu1, 1.f, ColorAlpha(wire, 0.75f));
                DrawLineEx(pd0, pd1, 1.f, ColorAlpha(wire, 0.75f));
                pu0 = pu1; pd0 = pd1;
            }
        } else stringLine(a, b);
        if (fret > 0.3f) {
            const float n = std::max(1.f, std::round(fret));
            const float fx = fretX(n) - (fretX(n) - fretX(n - 1)) * 0.28f, fy = stringY(s, fx);
            DrawCircleV(Vector2{ fx + 1, fy + 3 }, 8.f, rgb(0, 0, 0, 90));
            DrawCircleGradient(Vector2{ fx, fy }, 8.f, rgb(255, 216, 180, 235), rgb(214, 150, 112, 235));
        }
    }

    // Headless: the neck stops at a clamp block. Strings end here, and all tuning is
    // done at the fine tuners on the bridge.
    DrawRectangleRounded(Rectangle{ nutX - 21, cy - gtrHalfNeck(nutX) - 5, 24, 2 * gtrHalfNeck(nutX) + 10 }, 0.2f, 4, rgb(24, 24, 26));
    for (float y : { cy - 20.f, cy, cy + 20.f }) {
        chromeRect(Rectangle{ nutX - 14, y - 9, 18, 18 }, 0.2f);
        hexBolt(Vector2{ nutX - 5, y }, 4.5f);
    }

    // The bar: it comes out on the treble side. Drag it to dive or pull up.
    const Vector2 armBase{ 1296 + tiltX, cy - 62 };
    const float armSwing = gArmAngle * 5.f;
    const Vector2 armMid{ armBase.x + 8, armBase.y - 60 }, armTip{ armBase.x + 92, armBase.y - 142 + armSwing };
    DrawLineBezier(Vector2{ armBase.x + 3, armBase.y + 3 }, Vector2{ armTip.x + 3, armTip.y + 4 }, 6.f, rgb(0, 0, 0, 80));
    DrawSplineSegmentBezierQuadratic(armBase, armMid, armTip, 5.f, rgb(170, 172, 178));
    DrawSplineSegmentBezierQuadratic(armBase, armMid, armTip, 1.6f, rgb(246, 246, 250));
    DrawCircleGradient(armBase, 8, rgb(230, 230, 236), rgb(110, 110, 116));
    DrawCircleGradient(armTip, 8, rgb(70, 70, 74), rgb(14, 14, 16));
    if (hitCircle(armTip, 26) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        gArmDrag = true; gArmStartY = gMouse.y;
        for (int s = 0; s < 6 && s < g->stringCount; ++s) gArmBase[s] = g->strings[s].hz;
    }
    if (gArmDrag) {
        const bool held = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        const float want = held ? std::clamp((gArmStartY - gMouse.y) / 8.f, -12.f, 3.f) : 0.f;
        if (want != gArmAngle) {
            gArmAngle = want;
            for (int s = 0; s < 6 && s < g->stringCount; ++s)
                if (g->strings[s].active && gArmBase[s] > 0) pushCmd(fxui::GtrRetune, s, 0, gArmBase[s] * std::pow(2.f, want / 12.f));
        }
        if (!held) gArmDrag = false;
    }

    // Mouse: on the neck, hold a fret and pick that string; over the pickups, strum.
    const bool left = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    auto nearest = [&](float x, float y) {
        int best = -1; float bd = 12.f;
        for (int s = 0; s < strings; ++s) { const float d = std::fabs(y - stringY(s, x)); if (d < bd) { bd = d; best = s; } }
        return best;
    };
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && gMouse.x > nutX - 30 && gMouse.x < fretX(24)) {
        const int s = nearest(gMouse.x, gMouse.y);
        if (s >= 0) {
            int n = 0;
            if (gMouse.x > nutX) for (n = 1; n < 24 && gMouse.x > fretX((float)n); ++n) {}
            pushCmd(fxui::GtrPluck, s, n, kOpenHz[s] * std::pow(2.f, n / 12.f));
            gGtrHeldString = s;
        }
    }
    if (!left && gGtrHeldString >= 0) { pushCmd(fxui::GtrRelease, gGtrHeldString); gGtrHeldString = -1; }
    const bool strumZone = gMouse.x > fretX(24) && gMouse.x < bridgeX && !gArmDrag;
    if (left && strumZone) {
        if (gGtrStrumY >= 0) {
            for (int s = 0; s < strings; ++s) {
                const float y = stringY(s, gMouse.x);
                if ((gGtrStrumY - y) * (gMouse.y - y) < 0 || (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && std::fabs(gMouse.y - y) < 8.f))
                    pushCmd(fxui::GtrPluck, s, 0, kOpenHz[s]);
            }
        }
        gGtrStrumY = gMouse.y;
    } else gGtrStrumY = -1.f;

    // String readouts + controls
    text("Hold a fret to play it.  Drag across the strings over the pickups to strum.  Drag the tremolo bar to dive or pull up.", 40, 510, 17, kDim, -1);
    Rectangle lcd{ 24, 112, 200, 300 };
    DrawRectangleRounded(lcd, 0.04f, 6, rgb(16, 12, 8));
    DrawRectangleRoundedLinesEx(lcd, 0.04f, 6, 2.f, rgb(70, 60, 44));
    text("STRINGS", lcd.x + 16, lcd.y + 10, 16, kAccent, -1);
    for (int s = 5; s >= 0; --s) {
        const fxui::LiveString* l = s < g->stringCount ? &g->strings[s] : nullptr;
        const float y = lcd.y + 40 + (5 - s) * 42.f;
        const bool on = l && l->active;
        DrawCircleV(Vector2{ lcd.x + 22, y + 10 }, 6, on ? kLive : rgb(40, 50, 42));
        const std::string n = on ? midiName(midiOf(l->hz)) : midiName(midiOf(kOpenHz[s]));
        text(n.c_str(), lcd.x + 40, y, 22, on ? kInk : kDim, -1);
        char hz[24]; sprintf_s(hz, "%.0f Hz", on ? l->hz : kOpenHz[s]);
        text(hz, lcd.x + lcd.width - 14, y + 4, 15, kDim, 1);
    }
    drawParamCards(Rectangle{ 20, 544, GuitarW - 54, 300 });
    classicSwitch(GuitarW - 158, 14);
}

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

void drawFret() {
    DrawRectangleGradientV(0, 0, (int)FretW, (int)FretH, rgb(32, 29, 27), rgb(18, 16, 15));
    text("Guitar Fretboard", 30, 16, 28, kInk, -1);
    classicSwitch(FretW - 158, 16);
    if (tabButton(Rectangle{ 300, 14, 110, 36 }, "Play", gFretTab == 0) && gFretTab != 0) { gFretTab = 0; gFretMapMode = false; gMapStr = -1; pushCmd(fxui::FretCancelBind); }
    if (tabButton(Rectangle{ 416, 14, 130, 36 }, "Map keys", gFretTab == 1) && gFretTab != 1) { gFretTab = 1; gFretMapMode = true; gMapStr = -1; }
    if (tabButton(Rectangle{ 552, 14, 170, 36 }, "Tune & build", gFretTab == 2) && gFretTab != 2) { gFretTab = 2; gFretMapMode = false; gMapStr = -1; pushCmd(fxui::FretCancelBind); }
    if (gFretMapMode) gFretTab = 1;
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

void drawSoundFont() {
    DrawRectangleGradientV(0, 0, (int)SfW, (int)SfH, rgb(44, 40, 36), rgb(24, 22, 20));
    text("SoundFont", 30, 16, 30, kInk, -1);
    classicSwitch(SfW - 158, 16);
    const bool none = g->textCount > 0 && std::strncmp(g->text[0], "No soundfont", 12) == 0;
    const Rectangle fileLcd{ 200, 14, 620, 38 };
    DrawRectangleRounded(fileLcd, 0.2f, 6, rgb(14, 20, 16));
    if (g->textCount > 0) text(g->text[0], fileLcd.x + 14, fileLcd.y + 10, 17, none ? kAccent : rgb(130, 240, 180), -1);
    // Rows: 0-5 master, 6 load, 7 reload (see SoundFontEngine::createRaylibScreen)
    if (g->paramCount >= 8) {
        if (pillButton(Rectangle{ 832, 18, 110, 32 }, "Load .sf2")) send(6, 1.f);
        if (pillButton(Rectangle{ 950, 18, 110, 32 }, "Reload")) send(7, 1.f);
        const Rectangle plate{ 20, 62, SfW - 40, 136 };
        const Color pc = rgb(206, 196, 170);
        DrawRectangleRounded(plate, 0.06f, 6, pc);
        for (int i = 0; i < 6; ++i) control(i, Vector2{ plate.x + plate.width * (i + 0.5f) / 6.f, plate.y + 56 }, pc, 22);
    }

    const float rowH = 82, colW = (SfW - 50) / 2;
    if (!gSfInit) { for (int c = 0; c < 16; ++c) gSfShown[c] = (float)g->chPreset[c]; gSfInit = true; }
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
        const bool missing = !none && !(drums ? g->kitExists : g->presetExists)[preset & 127];
        text(drums ? g->kitName[preset & 127] : g->presetName[preset & 127], name.x + 10, name.y + 8, 17, missing ? rgb(230, 150, 90) : rgb(150, 245, 190), -1);
        text(missing ? "not in this file" : "click for list  v", name.x + 10, name.y + 31, 13, rgb(90, 150, 115), -1);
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
        const float cellW = (box.width - 30) / 4, cellH = (box.height - 56) / 32;
        bool chose = false;
        for (int p = 0; p < 128; ++p) {
            const Rectangle r{ box.x + 15 + (p / 32) * cellW, box.y + 48 + (p % 32) * cellH, cellW - 6, cellH - 1 };
            const bool cur = g->chPreset[gSfDrop] == p, hot = hit(r), exists = none || (dropDrums ? g->kitExists : g->presetExists)[p];
            if (cur || hot) DrawRectangleRec(r, cur ? kAccent : rgb(70, 66, 60));
            char line[48]; sprintf_s(line, "%3d  %s", p, dropDrums ? g->kitName[p] : g->presetName[p]);
            text(line, r.x + 6, r.y + 1, 15, cur ? rgb(24, 18, 10) : exists ? kInk : rgb(110, 104, 96), -1);
            if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { pushCmd(fxui::SfPreset, gSfDrop, p); chose = true; }
        }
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
    { char b[24]; sprintf_s(b, "%.1f ms", g->params[7].value); stepper(cx, y, 7, 0.5f, b); }
    y += rowStep;
    rowLabel(y, "Latency cap", "Most samples buffered before the bus skips ahead with a crossfade. Auto = 2x the target.", area(y));
    { char b[24]; if (g->params[8].value < 1.f) sprintf_s(b, "Auto"); else sprintf_s(b, "%.0f", g->params[8].value); stepper(cx, y, 8, 256.f, b); }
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
    knob(9, Vector2{ right.x + right.width * 0.5f, right.y + 250 }, 44, rgb(206, 196, 170), false);
    { char b[24]; sprintf_s(b, "%+.1f dB", g->params[9].value); text(b, right.x + right.width * 0.5f, right.y + 322, 20, rgb(50, 34, 16)); }
    const Rectangle apply{ right.x + 120, right.y + 366, right.width - 240, 48 };
    DrawRectangleRounded(Rectangle{ apply.x, apply.y + 3, apply.width, apply.height }, 0.3f, 8, rgb(0, 0, 0, 120));
    DrawRectangleRounded(apply, 0.3f, 8, !modal && hit(apply) ? rgb(50, 170, 100) : rgb(36, 136, 80));
    text("APPLY & RESTART", apply.x + apply.width * 0.5f, apply.y + 13, 22, WHITE);
    if (!modal && hit(apply) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) send(10, 1.f);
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
