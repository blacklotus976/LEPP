// FxUiGuitar3D.inl -- the "guitar" screen of lepp_fxui.exe: the headless Floyd
// guitar in 3D, played with the mouse. Included inside FxUiMain.cpp's anonymous
// namespace after FxUiInstruments.inl (it uses their widgets and pushCmd).
//
// The guitar is built in the design's own coordinates, in mm: x across the body
// (treble side +), y along the strings (saddles at 0, nut at 648), z up out of
// the top (body top at 0, back at -30). The camera works in cm (raylib's far
// clip plane is 1000 units on every version), so the guitar is drawn inside a
// 0.1 scale.
//
// Mouse:
//   neck   left: a finger down (drag along = slide, sideways = bend), up = lift
//          ctrl+left: tap it (hammer-on)    right: pin / unpin a finger (chords)
//   body   left on a string: pluck there (shift: pinch harmonic); drag across: strum
//          right (hold): palm on the strings
//   bar tip, trigger blades: drag up / down.  knobs, gears: drag.  lever, rocker: click
//   piano keys: click and hold.  empty space: right-drag turns, wheel zooms, middle-drag moves

namespace g3 {

using V3 = Vector3;
inline V3 v3(float x, float y, float z) { return V3{ x, y, z }; }
inline V3 operator+(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline V3 operator-(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline V3 operator*(V3 a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline float len(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 norm(V3 a) { const float l = len(a); return l > 1e-9f ? a * (1.f / l) : v3(0, 0, 1); }
using V2 = Vector2;

// ── Geometry of the design (mm) ─────────────────────────────────────────────
constexpr float kScale = 648.f;
inline float stringXNut(int s) { return -17.5f + 7.f * s; }
inline float stringXSad(int s) { return -26.f + 10.4f * s; }
inline float stringX(int s, float y) { return stringXSad(s) + (stringXNut(s) - stringXSad(s)) * (y / kScale); }
constexpr float kZSad = 12.5f, kZNut = 11.0f;
inline float stringZ(float y) { return kZSad + (kZNut - kZSad) * (y / kScale); }
inline float fretY(float n) { return kScale * std::pow(2.f, -n / 12.f); }       // from the bridge
inline float neckHW(float y) { return 21.5f + (648.f - y) / 486.f * 6.5f; }
inline float crown(float x) { return 9.f - x * x / 800.f; }
inline float triggerY(int s) { return 34.f + (5 - s) * 15.f; }
const char* kNames[6] = { "E", "A", "D", "G", "B", "e" };

std::vector<V2> bezierPath(V2 start, const std::vector<std::array<V2, 3>>& segs, int per) {
    std::vector<V2> out{ start };
    V2 p0 = start;
    for (const auto& s : segs) {
        for (int k = 1; k <= per; ++k) {
            const float t = (float)k / per, u = 1 - t;
            out.push_back(V2{ u * u * u * p0.x + 3 * u * u * t * s[0].x + 3 * u * t * t * s[1].x + t * t * t * s[2].x,
                              u * u * u * p0.y + 3 * u * u * t * s[0].y + 3 * u * t * t * s[1].y + t * t * t * s[2].y });
        }
        p0 = s[2];
    }
    if (std::fabs(out.back().x - out.front().x) < 1e-3f && std::fabs(out.back().y - out.front().y) < 1e-3f) out.pop_back();
    return out;
}
float area2(const std::vector<V2>& p) { float a = 0; for (size_t i = 0; i < p.size(); ++i) { const V2 &u = p[i], &w = p[(i + 1) % p.size()]; a += u.x * w.y - w.x * u.y; } return a; }
std::vector<V2> bodyOutline() {
    auto o = bezierPath(V2{ -28, 165 }, {
        { V2{ -31, 195 }, V2{ -33, 230 }, V2{ -44, 246 } }, { V2{ -52, 257 }, V2{ -72, 250 }, V2{ -80, 225 } },
        { V2{ -92, 190 }, V2{ -104, 160 }, V2{ -122, 122 } }, { V2{ -133, 88 }, V2{ -136, 30 }, V2{ -132, -10 } },
        { V2{ -129, -60 }, V2{ -80, -98 }, V2{ -20, -98 } }, { V2{ 5, -98 }, V2{ 30, -97 }, V2{ 45, -92 } },
        { V2{ 60, -87 }, V2{ 74, -41 }, V2{ 76, -5 } }, { V2{ 78, 25 }, V2{ 80, 50 }, V2{ 79, 80 } },
        { V2{ 78, 115 }, V2{ 62, 150 }, V2{ 28, 165 } } }, 18);
    if (area2(o) < 0) std::reverse(o.begin(), o.end());
    return o;
}
std::vector<V2> pianoOutline() {
    auto o = bezierPath(V2{ 76, -12 }, {
        { V2{ 77.5f, 15 }, V2{ 79, 45 }, V2{ 79.5f, 70 } }, { V2{ 79.5f, 85 }, V2{ 78, 100 }, V2{ 75, 112 } },
        { V2{ 100, 112 }, V2{ 114, 75 }, V2{ 112, 40 } }, { V2{ 110, 10 }, V2{ 98, -10 }, V2{ 76, -12 } } }, 16);
    if (area2(o) < 0) std::reverse(o.begin(), o.end());
    return o;
}
std::vector<V2> guardOutline() {
    std::vector<V2> o = bezierPath(V2{ -28, 162 }, { { V2{ -60, 160 }, V2{ -78, 90 }, V2{ -68, 16 } } }, 16);
    o.push_back(V2{ 68, 16 });
    auto b = bezierPath(V2{ 68, 16 }, { { V2{ 72, 50 }, V2{ 72, 120 }, V2{ 50, 158 } } }, 16);
    o.insert(o.end(), b.begin() + 1, b.end());
    o.push_back(V2{ 28, 162 });
    if (area2(o) < 0) std::reverse(o.begin(), o.end());
    return o;
}

// ── Mesh building ───────────────────────────────────────────────────────────
struct Builder {
    std::vector<float> pos, nrm;
    void tri(V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc) {
        for (V3 p : { a, b, c }) { pos.push_back(p.x); pos.push_back(p.y); pos.push_back(p.z); }
        for (V3 n : { na, nb, nc }) { nrm.push_back(n.x); nrm.push_back(n.y); nrm.push_back(n.z); }
    }
    void tri(V3 a, V3 b, V3 c) { const V3 n = norm(cross(b - a, c - a)); tri(a, b, c, n, n, n); }
    void quad(V3 a, V3 b, V3 c, V3 d, V3 na, V3 nb, V3 nc, V3 nd) { tri(a, b, c, na, nb, nc); tri(a, c, d, na, nc, nd); }
    Mesh mesh() {
        Mesh m{};
        m.vertexCount = (int)pos.size() / 3; m.triangleCount = m.vertexCount / 3;
        m.vertices = (float*)MemAlloc((unsigned)(pos.size() * sizeof(float)));
        m.normals = (float*)MemAlloc((unsigned)(nrm.size() * sizeof(float)));
        m.texcoords = (float*)MemAlloc((unsigned)(m.vertexCount * 2 * sizeof(float)));
        std::memcpy(m.vertices, pos.data(), pos.size() * sizeof(float));
        std::memcpy(m.normals, nrm.data(), nrm.size() * sizeof(float));
        std::memset(m.texcoords, 0, (size_t)m.vertexCount * 2 * sizeof(float));
        UploadMesh(&m, false);
        return m;
    }
};

// Triangulate a simple CCW polygon (ear clipping).
std::vector<std::array<int, 3>> earClip(const std::vector<V2>& p) {
    std::vector<int> idx(p.size());
    for (size_t i = 0; i < p.size(); ++i) idx[i] = (int)i;
    std::vector<std::array<int, 3>> out;
    auto crossv = [](V2 a, V2 b, V2 c) { return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x); };
    int guard = 0;
    while (idx.size() > 3 && guard++ < 100000) {
        bool cut = false;
        for (size_t k = 0; k < idx.size(); ++k) {
            const int i0 = idx[(k + idx.size() - 1) % idx.size()], i1 = idx[k], i2 = idx[(k + 1) % idx.size()];
            if (crossv(p[i0], p[i1], p[i2]) <= 1e-6f) continue;
            bool inside = false;
            for (int j : idx) {
                if (j == i0 || j == i1 || j == i2) continue;
                if (crossv(p[i0], p[i1], p[j]) >= 0 && crossv(p[i1], p[i2], p[j]) >= 0 && crossv(p[i2], p[i0], p[j]) >= 0) { inside = true; break; }
            }
            if (inside) continue;
            out.push_back({ i0, i1, i2 });
            idx.erase(idx.begin() + (long)k);
            cut = true;
            break;
        }
        if (!cut) break;
    }
    if (idx.size() == 3) out.push_back({ idx[0], idx[1], idx[2] });
    return out;
}

// A slab with rounded edges: the outline extruded from z0 to z1, edge radius r.
Mesh extrudeRounded(const std::vector<V2>& outline, float z0, float z1, float r) {
    Builder b;
    const int n = (int)outline.size();
    std::vector<V2> nrm2(n);
    for (int i = 0; i < n; ++i) {
        const V2 a = outline[(i + n - 1) % n], c = outline[(i + 1) % n];
        V2 t{ c.x - a.x, c.y - a.y };
        const float l = std::sqrt(t.x * t.x + t.y * t.y) + 1e-9f;
        nrm2[i] = V2{ t.y / l, -t.x / l };   // outward for CCW
    }
    // profile: inset and z for each ring, bottom round -> wall -> top round
    struct Ring { float inset, z, nz, nr; };
    std::vector<Ring> rings;
    const int seg = 5;
    for (int k = 0; k <= seg; ++k) { const float a = -1.5708f + 1.5708f * k / seg; rings.push_back({ r - r * std::cos(a), z0 + r + r * std::sin(a), std::sin(a), std::cos(a) }); }
    for (int k = 0; k <= seg; ++k) { const float a = 1.5708f * k / seg; rings.push_back({ r - r * std::cos(a), z1 - r + r * std::sin(a), std::sin(a), std::cos(a) }); }
    auto P = [&](int ring, int i) { const Ring& R = rings[ring]; return v3(outline[i].x - nrm2[i].x * R.inset, outline[i].y - nrm2[i].y * R.inset, R.z); };
    auto N = [&](int ring, int i) { const Ring& R = rings[ring]; return norm(v3(nrm2[i].x * R.nr, nrm2[i].y * R.nr, R.nz)); };
    for (size_t k = 0; k + 1 < rings.size(); ++k)
        for (int i = 0; i < n; ++i) {
            const int j = (i + 1) % n;
            b.quad(P((int)k, i), P((int)k, j), P((int)k + 1, j), P((int)k + 1, i), N((int)k, i), N((int)k, j), N((int)k + 1, j), N((int)k + 1, i));
        }
    std::vector<V2> top(n), bot(n);
    for (int i = 0; i < n; ++i) { const V3 t = P((int)rings.size() - 1, i), d = P(0, i); top[i] = V2{ t.x, t.y }; bot[i] = V2{ d.x, d.y }; }
    for (auto& t : earClip(top)) b.tri(v3(top[t[0]].x, top[t[0]].y, z1), v3(top[t[1]].x, top[t[1]].y, z1), v3(top[t[2]].x, top[t[2]].y, z1), v3(0, 0, 1), v3(0, 0, 1), v3(0, 0, 1));
    for (auto& t : earClip(bot)) b.tri(v3(bot[t[0]].x, bot[t[0]].y, z0), v3(bot[t[2]].x, bot[t[2]].y, z0), v3(bot[t[1]].x, bot[t[1]].y, z0), v3(0, 0, -1), v3(0, 0, -1), v3(0, 0, -1));
    return b.mesh();
}

Mesh neckBackMesh() {
    Builder b;
    std::vector<float> ys;
    for (float y = 140; y <= 640; y += 10) ys.push_back(y);
    for (float y = 645; y <= 692; y += 3) ys.push_back(y);
    const int seg = 16;
    auto ring = [&](float y, int i, V3& p, V3& n) {
        const float end = y > 652 ? std::sqrt(std::max(0.02f, 1.f - ((y - 652) / 40.5f) * ((y - 652) / 40.5f))) : 1.f;
        const float hw = (y > 652 ? 22.f : neckHW(y)) * end, dp = (23 - (y - 140) / 532 * 3) * end;
        const float a = 3.14159f * i / seg;
        p = v3(-std::cos(a) * hw, y, 3 - std::sin(a) * dp);
        n = norm(v3(-std::cos(a) / std::max(1.f, hw), 0, -std::sin(a) / std::max(1.f, dp)));
    };
    for (size_t j = 0; j + 1 < ys.size(); ++j)
        for (int i = 0; i < seg; ++i) {
            V3 a, na, c, nc, d, nd, e, ne;
            ring(ys[j], i, a, na); ring(ys[j], i + 1, c, nc); ring(ys[j + 1], i + 1, d, nd); ring(ys[j + 1], i, e, ne);
            b.quad(a, e, d, c, na, ne, nd, nc);
        }
    return b.mesh();
}

// The fingerboard: crowned top over the neck, from the body to the nut, plus the
// headless pad past the nut.
Mesh boardMesh() {
    Builder b;
    const int nx = 14;
    const float y0 = 158, y1 = 651;
    auto top = [&](float y, int i) { const float hw = neckHW(y), x = -hw + 2 * hw * i / nx; return v3(x, y, crown(x)); };
    auto tn = [&](float y, int i) { const float hw = neckHW(y), x = -hw + 2 * hw * i / nx; return norm(v3(x / 400.f, 0, 1)); };
    for (int i = 0; i < nx; ++i) b.quad(top(y0, i), top(y0, i + 1), top(y1, i + 1), top(y1, i), tn(y0, i), tn(y0, i + 1), tn(y1, i + 1), tn(y1, i));
    for (int sd : { -1, 1 }) {
        const V3 a = v3(sd * neckHW(y0), y0, 3), c = v3(sd * neckHW(y1), y1, 3), A = v3(sd * neckHW(y0), y0, crown(neckHW(y0))), C = v3(sd * neckHW(y1), y1, crown(neckHW(y1)));
        const V3 n = v3((float)sd, 0, 0);
        if (sd > 0) b.quad(a, c, C, A, n, n, n, n); else b.quad(a, A, C, c, n, n, n, n);
    }
    return b.mesh();
}

Mesh cylinderUnit(int slices) {   // radius 1, axis +y from 0 to 1, capped
    Builder b;
    for (int i = 0; i < slices; ++i) {
        const float a0 = 6.2832f * i / slices, a1 = 6.2832f * (i + 1) / slices;
        const V3 n0 = v3(std::cos(a0), 0, std::sin(a0)), n1 = v3(std::cos(a1), 0, std::sin(a1));
        b.quad(n0, v3(n0.x, 1, n0.z), v3(n1.x, 1, n1.z), n1, n0, n0, n1, n1);
        b.tri(v3(0, 1, 0), v3(n1.x, 1, n1.z), v3(n0.x, 1, n0.z), v3(0, 1, 0), v3(0, 1, 0), v3(0, 1, 0));
        b.tri(v3(0, 0, 0), n0, n1, v3(0, -1, 0), v3(0, -1, 0), v3(0, -1, 0));
    }
    return b.mesh();
}

Mesh helixUnit(int turns = 14, float coilR = 1.f, float wire = 0.13f) {   // a coil spring, length 1 along +y (scale y only)
    Builder b;
    const int per = 14, around = 7;
    auto c = [&](float t) { const float a = t * 6.2832f * turns; return v3(std::cos(a) * coilR, t, std::sin(a) * coilR); };
    const int N = turns * per;
    for (int k = 0; k < N; ++k) {
        const float t0 = (float)k / N, t1 = (float)(k + 1) / N;
        const V3 p0 = c(t0), p1 = c(t1), T = norm(p1 - p0);
        const V3 r0 = norm(v3(p0.x, 0, p0.z)), r1 = norm(v3(p1.x, 0, p1.z));
        const V3 b0 = norm(cross(T, r0)), b1 = norm(cross(T, r1));
        for (int i = 0; i < around; ++i) {
            const float a = 6.2832f * i / around, a2 = 6.2832f * (i + 1) / around;
            auto ring = [&](V3 p, V3 r, V3 bb, float ang) { return p + (r * std::cos(ang) + bb * std::sin(ang)) * wire; };
            auto rn = [&](V3 r, V3 bb, float ang) { return norm(r * std::cos(ang) + bb * std::sin(ang)); };
            b.quad(ring(p0, r0, b0, a), ring(p1, r1, b1, a), ring(p1, r1, b1, a2), ring(p0, r0, b0, a2), rn(r0, b0, a), rn(r1, b1, a), rn(r1, b1, a2), rn(r0, b0, a2));
        }
    }
    return b.mesh();
}

// ── Lighting shader ─────────────────────────────────────────────────────────
const char* kVS = R"(#version 330
in vec3 vertexPosition; in vec3 vertexNormal;
uniform mat4 mvp; uniform mat4 matModel; uniform mat4 matNormal;
out vec3 fragPos; out vec3 fragNormal;
void main() {
    fragPos = vec3(matModel * vec4(vertexPosition, 1.0));
    fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
    gl_Position = mvp * vec4(vertexPosition, 1.0);
})";
const char* kFS = R"(#version 330
in vec3 fragPos; in vec3 fragNormal;
uniform vec4 colDiffuse; uniform vec3 viewPos; uniform float shine; uniform float metal; uniform int kind;
out vec4 finalColor;
float hash(vec3 p) { return fract(sin(dot(p, vec3(127.1, 311.7, 74.7))) * 43758.5453); }
float vnoise(vec3 p) {
    vec3 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
void main() {
    vec3 n = normalize(fragNormal);
    vec3 v = normalize(viewPos - fragPos);
    if (dot(n, v) < 0.0) n = -n;
    vec3 base = colDiffuse.rgb;
    float sh = shine, mt = metal;
    vec3 p = fragPos;
    if (kind == 1) {          // wood: grain along the length, rings across it
        float w = vnoise(vec3(p.x * 0.35, p.y * 0.012, p.z * 0.35)) * 6.0 + vnoise(p * vec3(1.6, 0.05, 1.6)) * 1.5;
        float grain = 0.5 + 0.5 * sin(p.x * 0.9 + w * 3.0);
        float pores = vnoise(p * vec3(3.0, 0.4, 3.0));
        base *= 0.78 + 0.32 * grain - 0.12 * pores;
    } else if (kind == 2) {   // paint: metallic flake under a clear coat
        float flake = hash(floor(p * 1.3));
        float fade = clamp(80.0 / length(viewPos - fragPos), 0.0, 1.0);   // fine flake only shows up close
        base *= 1.0 + (flake - 0.5) * 0.07 * fade;
        sh = 1.0;
    } else if (kind == 3) {   // wound string: the winding shows as fine ridges
        base *= 0.72 + 0.28 * smoothstep(0.15, 0.55, abs(fract(p.y * 1.25) - 0.5) * 2.0);
    } else if (kind == 4) {   // brushed steel
        base *= 0.9 + 0.12 * vnoise(vec3(p.x * 6.0, p.y * 0.08, p.z * 6.0));
    }
    vec3 L1 = normalize(vec3(-0.45, -0.35, 0.82)), L2 = normalize(vec3(0.7, 0.4, 0.35)), L3 = normalize(vec3(0.1, 0.9, -0.3));
    float d = max(dot(n, L1), 0.0) * 0.85 + max(dot(n, L2), 0.0) * 0.35 + max(dot(n, L3), 0.0) * 0.2;
    float hemi = 0.5 + 0.5 * n.z;
    vec3 amb = mix(vec3(0.10, 0.09, 0.09), vec3(0.32, 0.33, 0.37), hemi);
    vec3 col = base * (amb + d * vec3(1.0, 0.97, 0.92) * (1.0 - mt * 0.6));
    float s = 0.0;
    for (int k = 0; k < 2; ++k) {
        vec3 L = k == 0 ? L1 : L2;
        vec3 h = normalize(L + v);
        s += pow(max(dot(n, h), 0.0), mix(12.0, 160.0, sh)) * (k == 0 ? 1.0 : 0.5);
    }
    vec3 r = reflect(-v, n);
    vec3 env = mix(vec3(0.12, 0.11, 0.11), vec3(0.85, 0.87, 0.92), smoothstep(-0.2, 0.6, r.z));
    float fres = pow(1.0 - max(dot(n, v), 0.0), 4.0);
    col += s * mix(vec3(0.35), base + 0.4, mt) * (0.3 + sh);
    col = mix(col, env * mix(vec3(1.0), base, mt * 0.7), mt * 0.55 + fres * sh * (kind == 2 ? 0.6 : 0.35));
    finalColor = vec4(pow(col, vec3(0.92)), colDiffuse.a);
})";

struct Mat { Color c; float shine, metal; int kind = 0; };   // kind: 1 wood, 2 paint, 3 wound string, 4 brushed steel
const Mat kChrome{ { 200, 203, 210, 255 }, 0.9f, 1.f }, kSteel{ { 150, 152, 158, 255 }, 0.6f, 0.9f, 4 }, kBrass{ { 214, 172, 88, 255 }, 0.8f, 1.f },
          kBlack{ { 22, 22, 24, 255 }, 0.45f, 0.f }, kIvory{ { 236, 228, 206, 255 }, 0.55f, 0.f }, kCream{ { 226, 214, 182, 255 }, 0.4f, 0.f },
          kBody{ { 62, 124, 180, 255 }, 0.9f, 0.3f, 2 }, kMaple{ { 214, 172, 112, 255 }, 0.35f, 0.f, 1 }, kRose{ { 70, 40, 27, 255 }, 0.2f, 0.f, 1 },
          kFret{ { 222, 222, 226, 255 }, 0.95f, 1.f }, kDot{ { 245, 240, 228, 255 }, 0.6f, 0.f }, kWound{ { 196, 170, 126, 255 }, 0.8f, 1.f, 3 },
          kPlain{ { 228, 230, 236, 255 }, 0.95f, 1.f }, kCopper{ { 190, 110, 60, 255 }, 0.7f, 0.9f }, kWood{ { 140, 80, 44, 255 }, 0.5f, 0.f, 1 },
          kSkin{ { 236, 186, 156, 255 }, 0.25f, 0.f }, kCavity{ { 12, 12, 14, 255 }, 0.1f, 0.f }, kMagnet{ { 90, 90, 96, 255 }, 0.5f, 0.6f },
          kRed{ { 210, 60, 40, 255 }, 0.4f, 0.f }, kPaper{ { 245, 245, 240, 255 }, 0.2f, 0.f }, kFilter{ { 214, 140, 60, 255 }, 0.2f, 0.f },
          kEmber{ { 255, 110, 30, 255 }, 0.2f, 0.f }, kGreen{ { 40, 120, 70, 255 }, 0.4f, 0.f }, kCable{ { 18, 18, 20, 255 }, 0.35f, 0.f },
          kInconel{ { 176, 178, 170, 255 }, 0.7f, 0.95f }, kBeCu{ { 214, 150, 104, 255 }, 0.75f, 1.f }, kTitan{ { 150, 146, 140, 255 }, 0.55f, 0.9f, 4 };

struct Scene {
    bool ready = false;
    Shader sh{};
    int locView = -1, locShine = -1, locMetal = -1, locKind = -1;
    Model cube{}, cyl{}, cyl6{}, sphere{}, body{}, guard{}, piano{}, neck{}, board{}, helix{};
    Model mainSpring{}, balanceSpring{}, triggerSpring{};   // to scale: see buildScene
    RenderTexture2D rt{};
    int rtW = 0, rtH = 0;
    Camera3D cam{};
    V3 tgt = v3(1, 6, 0);        // cm
    float yaw = -0.35f, pitch = 1.05f, dist = 120.f;
    V3 tgtGoal = v3(1, 6, 0); float yawGoal = -0.35f, pitchGoal = 1.05f, distGoal = 120.f;
    bool xray = false;
};
Scene S;

void use(const Mat& m, float alpha = 1.f) {
    SetShaderValue(S.sh, S.locShine, &m.shine, SHADER_UNIFORM_FLOAT);
    SetShaderValue(S.sh, S.locMetal, &m.metal, SHADER_UNIFORM_FLOAT);
    SetShaderValue(S.sh, S.locKind, &m.kind, SHADER_UNIFORM_INT);
    (void)alpha;
}
Color tint(const Mat& m, float alpha = 1.f) { Color c = m.c; c.a = (unsigned char)(255 * alpha); return c; }
void draw(Model& md, const Mat& m, float alpha = 1.f) { use(m); DrawModel(md, v3(0, 0, 0), 1.f, tint(m, alpha)); }

void box(V3 c, V3 size, const Mat& m, float rotZdeg = 0.f) {
    rlPushMatrix(); rlTranslatef(c.x, c.y, c.z); if (rotZdeg != 0.f) rlRotatef(rotZdeg, 0, 0, 1); rlScalef(size.x, size.y, size.z);
    draw(S.cube, m); rlPopMatrix();
}
// A cylinder between two points.
void rod(V3 a, V3 b, float r, const Mat& m, bool fine = true, float alpha = 1.f) {
    const V3 d = b - a; const float l = len(d);
    if (l < 1e-4f) return;
    const V3 dir = d * (1.f / l), y = v3(0, 1, 0);
    V3 ax = cross(y, dir); const float s = len(ax), c = dot(y, dir);
    rlPushMatrix(); rlTranslatef(a.x, a.y, a.z);
    if (s > 1e-6f) rlRotatef(std::atan2(s, c) * RAD2DEG, ax.x / s, ax.y / s, ax.z / s);
    else if (c < 0) rlRotatef(180, 1, 0, 0);
    rlScalef(r, l, r);
    draw(fine ? S.cyl : S.cyl6, m, alpha);
    rlPopMatrix();
}
void ball(V3 c, V3 r, const Mat& m) { rlPushMatrix(); rlTranslatef(c.x, c.y, c.z); rlScalef(r.x, r.y, r.z); draw(S.sphere, m); rlPopMatrix(); }
void disc(V3 c, float r, float h, const Mat& m) { rod(c, c + v3(0, 0, h), r, m); }   // upright cylinder from c

void buildScene() {
    if (S.ready) return;
    S.sh = LoadShaderFromMemory(kVS, kFS);
    S.locView = GetShaderLocation(S.sh, "viewPos");
    S.locShine = GetShaderLocation(S.sh, "shine");
    S.locMetal = GetShaderLocation(S.sh, "metal");
    S.locKind = GetShaderLocation(S.sh, "kind");
    auto mk = [](Mesh m) { Model md = LoadModelFromMesh(m); md.materials[0].shader = S.sh; return md; };
    S.cube = mk(GenMeshCube(1, 1, 1));
    S.cyl = mk(cylinderUnit(20));
    S.cyl6 = mk(cylinderUnit(7));
    S.sphere = mk(GenMeshSphere(1, 12, 16));
    S.body = mk(extrudeRounded(bodyOutline(), -30, 0, 3.5f));
    S.guard = mk(extrudeRounded(guardOutline(), 0, 1.6f, 0.6f));
    S.piano = mk(extrudeRounded(pianoOutline(), -14, 0.5f, 1.5f));
    S.neck = mk(neckBackMesh());
    S.board = mk(boardMesh());
    S.helix = mk(helixUnit());
    // The springs as specified (mm): main Floyd springs Inconel X-750, 1.1 wire, 9.5 OD, 26 coils;
    // balance springs Inconel, 1.6 wire, 7.4 mean, 6 coils; trigger springs BeCu, 0.6 wire, 3.4 mean, 10 coils.
    S.mainSpring = mk(helixUnit(26, 4.2f, 0.55f));
    S.balanceSpring = mk(helixUnit(6, 3.7f, 0.8f));
    S.triggerSpring = mk(helixUnit(10, 1.7f, 0.3f));
    S.ready = true;
}

// ── Picking ─────────────────────────────────────────────────────────────────
struct Ray3 { V3 o, d; };   // mm
Ray3 gRay{};
bool gRayValid = false;

Ray3 makeRay(V2 px, float w, float h) {
    const Camera3D& c = S.cam;
    const V3 f = norm(c.target - c.position), r = norm(cross(f, c.up)), u = cross(r, f);
    const float t = std::tan(c.fovy * DEG2RAD * 0.5f), nx = 2 * px.x / w - 1, ny = 1 - 2 * px.y / h;
    return Ray3{ c.position * 10.f, norm(f + r * (nx * t * (w / h)) + u * (ny * t)) };
}
bool hitPlaneZ(const Ray3& r, float z, V3& p) {
    if (std::fabs(r.d.z) < 1e-6f) return false;
    const float t = (z - r.o.z) / r.d.z;
    if (t <= 0) return false;
    p = r.o + r.d * t; return true;
}
float hitSphere(const Ray3& r, V3 c, float rad) {   // distance along the ray, or -1
    const V3 oc = r.o - c; const float b = dot(oc, r.d), cc = dot(oc, oc) - rad * rad, h = b * b - cc;
    if (h < 0) return -1; const float t = -b - std::sqrt(h); return t > 0 ? t : -1;
}
// ── Live state the screen keeps ─────────────────────────────────────────────
enum class Drag { None, Orbit, Pan, Fret, Strum, Bar, Trigger, Knob, Piano, Mute };
struct Ui {
    Drag drag = Drag::None;
    int str = -1, param = -1, key = -1;
    float startMm = 0, startX = 0, bar = 0, trig = 0, knob0 = 0;
    V2 last{}, start{};
    float lastStrumY = 0;
    std::array<std::array<float, 4>, 6> pinned{};   // pinned finger mm per string (0 = none), fingers 1..3
    std::string hover;
    bool barHold = false;
    float barHoldValue = 0.f;
    float trigLatch[6] = {};
    int view = 0;
} U;

float paramValue(const char* name, float dflt = 0.f) { const int i = findParam(name); return i >= 0 ? valueOf(i) : dflt; }
void setView(int v) {
    // cm: position, target (the design's VIEWS, /10), as yaw / pitch / distance around the target
    struct Vw { V3 pos, tgt; };
    static const Vw views[] = {
        { v3(-30, 4, 112), v3(2, 26, 0) }, { v3(-13, -12, 74), v3(0, 6, 0) }, { v3(-12, -21, 29), v3(1, -1, 0.5f) },
        { v3(25, 2, 23), v3(7, 5, 0.5f) }, { v3(-16, -6, -34), v3(0, 5, -2) }, { v3(17, -23, 52), v3(3, 1, -1) }, { v3(19, 56, 26), v3(0, 64, 0.8f) } };
    v = std::clamp(v, 0, 6);
    U.view = v;
    const V3 d = views[v].pos - views[v].tgt;
    S.tgtGoal = views[v].tgt; S.distGoal = len(d);
    S.pitchGoal = std::acos(std::clamp(d.z / S.distGoal, -1.f, 1.f));
    S.yawGoal = std::atan2(d.y, d.x);
    S.xray = v == 4 || v == 5;
}

// ── Drawing the guitar ──────────────────────────────────────────────────────
void drawHumbucker(float y) {
    box(v3(0, y, 1.9f), v3(71, 38, 1.6f), kCream);
    for (float dy : { 8.7f, -8.7f }) {
        box(v3(0, y + dy, 4.6f), v3(67, 17, 5.2f), kBlack);
        for (int i = 0; i < 6; ++i) disc(v3(-26 + i * 10.4f, y + dy, 7.1f), 2.3f, 0.6f, dy > 0 ? kChrome : kSteel);
    }
}
void drawKnob(V3 c, float value, const Mat& m, float scale = 1.f) {
    const float a = -(value - 0.5f) * 3.14159f * 1.5f;
    disc(c, 12 * scale, 2.8f * scale, m);
    disc(c + v3(0, 0, 2.8f * scale), 9.4f * scale, 13 * scale, m);
    disc(c + v3(0, 0, 15.8f * scale), 8.6f * scale, 1.2f * scale, m);
    box(c + v3(-std::sin(a) * 6 * scale, std::cos(a) * 6 * scale, 17.1f * scale), v3(1.3f * scale, 6 * scale, 0.5f), kBlack, a * RAD2DEG);
    for (int k = 0; k < 11; ++k) {   // the scale printed around it
        const float t = (k / 10.f - 0.5f) * 3.14159f * 1.5f;
        box(v3(c.x - std::sin(t) * 15.5f * scale, c.y + std::cos(t) * 15.5f * scale, 0.15f), v3(0.7f, 2.6f * scale, 0.3f), kIvory, t * RAD2DEG);
    }
}
void drawGear(V3 c, float value, const Mat& m) {
    const float a = value * 4.5f;
    disc(c, 2.5f, 1.5f, m);
    for (int t = 0; t < 10; ++t) { const float an = t / 10.f * 6.2832f + a; box(c + v3(std::cos(an) * 2.6f, std::sin(an) * 2.6f, 0.75f), v3(0.8f, 0.7f, 1.3f), m, an * RAD2DEG); }
    box(c + v3(0, 0, 1.6f), v3(0.5f, 3.4f, 0.25f), kBlack, a * RAD2DEG);
}

// The pickup lever in its slot: 0 bridge H .. 3 neck H, with the four position marks.
void drawLever(V3 c, int pickup) {
    box(c + v3(0, 0, 0.5f), v3(16, 34, 1), kBlack);
    const float y = (pickup - 1.5f) * 9.f;
    rod(c + v3(0, y, 0.8f), c + v3(0, y + 2, 14), 1.4f, kChrome);
    ball(c + v3(0, y + 2, 15), v3(4.5f, 4.5f, 4.5f), kIvory);
    for (int k = 0; k < 4; ++k) box(c + v3(9.5f, (k - 1.5f) * 9.f, 0.3f), v3(3, 1.2f, 0.4f), k == pickup ? kRed : kIvory);
}
// The flush sustain rocker and its pilot light.
void drawRocker(V3 c, bool on) {
    box(c + v3(0, 0, 0.6f), v3(15, 24, 1.2f), kBlack);
    rlPushMatrix(); rlTranslatef(c.x, c.y, c.z + 1.6f); rlRotatef(on ? 8.f : -8.f, 1, 0, 0);
    box(v3(0, 5, 1), v3(11, 10, 3), kIvory); box(v3(0, -5, 1), v3(11, 10, 3), kBlack);
    rlPopMatrix();
    box(c + v3(10, 0, 0.4f), v3(2.5f, 2.5f, 0.6f), on ? kGreen : kBlack);
}
// One trigger: the slot, the slim I blade tilted by the lever position, its ivory cap.
void drawTriggerBlade(V3 c, float v) {
    box(c + v3(-1, 0, 0.2f), v3(10, 8.5f, 0.4f), kCavity);
    rlPushMatrix(); rlTranslatef(c.x, c.y, c.z); rlRotatef((-0.2f + v * 0.3f) * RAD2DEG, 0, 1, 0);
    box(v3(0, 0, 5), v3(2.4f, 7, 10), kChrome);
    box(v3(0, 0, 8), v3(2.6f, 7, 4), kIvory);
    rod(v3(-1.3f, 0, 10), v3(1.3f, 0, 10), 3.5f, kIvory);   // the cap sits across the blade
    rlPopMatrix();
}

// Bridge transform: tilt about the knife edges (x axis through y = 10, z = 0).
void bridgeBegin(float deg) { rlPushMatrix(); rlTranslatef(0, 10, 0); rlRotatef(-deg, 1, 0, 0); rlTranslatef(0, -10, 0); }
V3 bridgePoint(V3 p, float deg) {   // the same tilt, on a point
    const float a = -deg * DEG2RAD, y = p.y - 10, z = p.z;
    return v3(p.x, 10 + y * std::cos(a) - z * std::sin(a), y * std::sin(a) + z * std::cos(a));
}

V3 saddlePoint(int s, const fxui::GtrLive& L) {
    const float travel = s < L.count ? L.s[s].saddleMm : 0.f;
    return bridgePoint(v3(stringXSad(s), -travel * 2.f, kZSad), L.barDeg);   // saddle travel drawn x2 so it shows
}

void drawStrings(const fxui::GtrLive& L, double time) {
    for (int s = 0; s < std::min(6, L.count); ++s) {
        const fxui::GtrString& st = L.s[s];
        const V3 sad = saddlePoint(s, L);
        const V3 nut = v3(stringXNut(s), kScale, kZNut);
        const float r = 0.62f - 0.07f * s;
        const Mat& m = s < 3 ? kWound : kPlain;
        // the stopping point: a fret wire or a fingertip, pushed sideways by the bend
        V3 stop = nut;
        if (st.stopMm > 0.5f) {
            const float y = kScale - st.stopMm;
            stop = v3(stringX(s, y) + st.bendMm, y, crown(stringX(s, y)) + (st.fretted ? 1.15f : 0.05f));
        }
        if (st.stopMm > 0.5f) {
            // the dead part behind the finger: nut -> fingertip
            for (int k = 0; k < st.fingerCount; ++k) {
                const float y = kScale - st.fingers[k];
                const V3 f = v3(stringX(s, y) + (std::fabs(kScale - st.stopMm - y) < 30 ? st.bendMm : 0.f), y, crown(stringX(s, y)) + 0.8f);
                ball(f + v3(0, 0, 3.2f), v3(6.5f, 8.f, 3.8f), kSkin);
            }
            rod(nut, stop, r, m, false);
        }
        // the vibrating part: drawn as a moving band so the eye sees it ring
        const float amp = std::clamp(st.level * 3.f, 0.f, 1.f) * (2.2f - 0.15f * s);
        const int seg = amp > 0.05f ? 16 : 1;
        const float ph = (float)std::sin(time * (31.0 + 7.0 * s)) ;
        V3 prev = stop;
        for (int k = 1; k <= seg; ++k) {
            const float u = (float)k / seg;
            V3 p = stop + (sad - stop) * u;
            const float w = amp * std::sin(3.14159f * u) * ph;
            p = p + v3(w * 0.8f, 0, w * 0.6f);
            rod(prev, p, r, m, false);
            prev = p;
        }
        if (amp > 0.05f) {   // the blur of the swing
            rlDisableDepthMask();
            V3 pa = stop, pb = stop;
            for (int k = 1; k <= 16; ++k) {
                const float u = k / 16.f; const V3 p = stop + (sad - stop) * u;
                const float w = amp * std::sin(3.14159f * u);
                const V3 a = p + v3(w * 0.8f, 0, w * 0.6f), b = p - v3(w * 0.8f, 0, w * 0.6f);
                rod(pa, a, r * 0.6f, m, false, 0.25f); rod(pb, b, r * 0.6f, m, false, 0.25f);
                pa = a; pb = b;
            }
            rlEnableDepthMask();
        }
        // behind the saddle to the lock
        rod(sad, bridgePoint(v3(stringXSad(s), -22, 11.8f), L.barDeg), r, m, false);
    }
}

void drawGuitarScene(const fxui::GtrLive& L, double time) {
    const float bodyAlpha = S.xray ? 0.22f : 1.f;
    const float deg = L.barDeg;

    // ── Neck and headless end ──
    draw(S.neck, kMaple);
    draw(S.board, kRose);
    box(v3(0, 670, 5.5f), v3(44, 44, 5), kMaple);                  // pad where a headstock would be
    for (int n = 1; n <= 24; ++n) {                                  // frets only under G B E (treble half)
        const float y = fretY((float)n), hw = neckHW(y);
        rod(v3(0, y, crown(0) + 0.1f), v3(hw, y, crown(hw) + 0.1f), 1.05f, kFret, false);
    }
    auto dot = [&](float n, float k) { const float y = (fretY(n) + fretY(n - 1)) * 0.5f, x = neckHW(y) * k; disc(v3(x, y, crown(x) - 0.05f), 2.6f, 0.35f, kDot); };
    for (int n : { 3, 5, 7, 9, 15, 17, 19, 21 }) dot((float)n, 0.5f);
    for (int n : { 12, 24 }) { dot((float)n, 0.27f); dot((float)n, 0.73f); }
    box(v3(0, 648, 11.2f), v3(44, 9, 7), kBlack);                   // locking nut
    for (float x : { -14.f, 0.f, 14.f }) { box(v3(x, 648, 15.8f), v3(12, 8, 2.2f), kSteel); disc(v3(x, 648, 16.9f), 2.2f, 1.6f, kChrome); }
    // cigarette holder in the headstock's place
    for (float x : { -8.f, 8.f }) { box(v3(x, 672, 9.f), v3(3, 10, 1.6f), kBrass); rod(v3(x, 667, 10), v3(x, 677, 15), 1.1f, kBrass); rod(v3(x, 677, 15), v3(x, 672, 19), 1.1f, kBrass); }
    {   // and the cigarette
        const V3 c = v3(0, 672, 15);
        rod(c + v3(-37, 0, 0), c + v3(-13, 0, 0), 4, kFilter);
        rod(c + v3(-13, 0, 0), c + v3(43, 0, 0), 4, kPaper);
        rod(c + v3(43, 0, 0), c + v3(47, 0, 0), 4.05f, kEmber);
    }

    // ── Body ──
    if (!S.xray) draw(S.body, kBody);
    if (!S.xray) {
        draw(S.guard, kBlack);
        box(v3(0, -22, 0.15f), v3(80, 76, 0.3f), kCavity);          // the bridge rout
        box(v3(0, -62, 0.4f), v3(82, 44, 1.2f), kBlack);            // tail lid (springs under it)
    }

    // pickups: bridge H, single, Sus, neck H
    drawHumbucker(38);
    box(v3(0, 72, 1.9f), v3(84, 16, 1.5f), kCream); box(v3(0, 72, 4.4f), v3(70, 14, 5.5f), kCream);
    for (int i = 0; i < 6; ++i) disc(v3(-26 + i * 10.4f, 72, 7.1f), 2.4f, 0.6f, kMagnet);
    box(v3(0, 104, 1.9f), v3(76, 23, 1.5f), kBlack); box(v3(0, 104, 4.f), v3(68, 20, 4.8f), kCopper);
    box(v3(0, 104, 7.f), v3(70, 6, 1.2f), kBrass); box(v3(0, 95, 6.8f), v3(70, 1, 1.4f), kBrass); box(v3(0, 113, 6.8f), v3(70, 1, 1.4f), kBrass);
    drawHumbucker(136);

    // four knobs on the horn, the lever under Amp and Sus drive, the rocker under Sus harmonic
    drawKnob(v3(-62, 208, 0), paramValue("GAIN", 0.35f), kBrass);
    drawKnob(v3(-78, 178, 0), paramValue("AMP", 0.7f), kBrass);
    drawKnob(v3(-90, 146, 0), paramValue("SUS DRIVE", 0.6f), kBrass);
    drawKnob(v3(-102, 112, 0), paramValue("SUS HARM", 0.f), kBrass);
    drawLever(v3(-62, 142, 0), L.pickup);
    drawRocker(v3(-94, 80, 0), L.sustainOn != 0);
    // strap buttons
    for (V3 p : { v3(-60, 253, -15), v3(-20, -99, -15) }) { rod(p, p + (p.y > 0 ? v3(0, 7, 0) : v3(0, -7, 0)), 3.6f, kChrome); rod(p + (p.y > 0 ? v3(0, 7, 0) : v3(0, -7, 0)), p + (p.y > 0 ? v3(0, 10, 0) : v3(0, -10, 0)), 6.5f, kChrome); }

    // ── Floyd: knife posts, base plate, saddles, fine tuners, bar ──
    for (float x : { -39.f, 39.f }) { disc(v3(x, 10, 0), 5.5f, 5, kChrome); disc(v3(x, 10, 5), 3.5f, 2, kSteel); }
    bridgeBegin(deg);
    box(v3(0, -12, 3), v3(76, 56, 3), kChrome);
    box(v3(0, -11, -10.5f), v3(46, 18, 24), kSteel);
    for (int s = 0; s < 6; ++s) {
        const float travel = s < L.count ? L.s[s].saddleMm * 2.f : 0.f;
        const float x = stringXSad(s);
        box(v3(x, -9 - travel, 7.4f), v3(9.6f, 28, 6.2f), kChrome);
        disc(v3(x, -16 - travel, 10.5f), 2.4f, 1.6f, kBlack);
        rod(v3(x, -22, 8), v3(x, -52, 8), 1.9f, kSteel);
        rod(v3(x, -52, 8), v3(x, -58, 8), 4, kBlack);
    }
    // the bar socket and arm (it moves with the bridge)
    disc(v3(41, -8, 2), 4.2f, 6, kChrome);
    {
        const V3 pts[] = { v3(41, -8, 3), v3(41, -8, 18), v3(52, 8, 34), v3(84, 60, 46), v3(100, 132, 48) };
        for (int k = 0; k + 1 < 5; ++k) rod(pts[k], pts[k + 1], 2.9f, kChrome);
        ball(v3(100, 132, 48), v3(5, 5, 5), kIvory);
    }
    rlPopMatrix();

    // ── Six trigger blades, two gears in front of each ──
    for (int s = 0; s < 6; ++s) {
        const float y = triggerY(s), v = s < L.count ? L.s[s].trigger : 0.f;
        drawTriggerBlade(v3(58, y, 0), v);
        const float reach = s < L.count ? L.s[s].range : 1.07f, str = s < L.count ? L.s[s].strength : 1.f;
        drawGear(v3(66, y + 3.3f, 0.2f), (reach - 0.3f) / 1.2f, kBrass);
        drawGear(v3(66, y - 3.3f, 0.2f), (str - 0.6f) / 3.4f, kChrome);
    }

    // ── Mini piano along the edge beside the triggers ──
    draw(S.piano, kWood);
    {
        static const int white[7] = { 0, 2, 4, 5, 7, 9, 11 };
        static const float blackAt[5] = { 0.5f, 1.5f, 3.5f, 4.5f, 5.5f };
        static const int blackKey[5] = { 1, 3, 6, 8, 10 };
        const float top = 104, w = 13.f;
        for (int k = 0; k < 7; ++k) {
            const bool down = (L.pianoKeys >> white[k]) & 1;
            box(v3(95.5f, top - (k + 0.5f) * w, down ? 0.4f : 1.4f), v3(22, w - 0.8f, 3), kIvory);
        }
        for (int k = 0; k < 5; ++k) {
            const bool down = (L.pianoKeys >> blackKey[k]) & 1;
            box(v3(99.5f, top - (blackAt[k] + 0.5f) * w, down ? 2.6f : 3.6f), v3(13, 7, 4), kBlack);
        }
        drawKnob(v3(91, 110.5f, 0), paramValue("P GAIN", 0.3f), kBrass, 0.38f);
        drawKnob(v3(88, -6.5f, 0), paramValue("P AMP", 0.7f), kBrass, 0.38f);
        // the two magnets that hold it
        disc(v3(77, -6, -9), 4.5f, 1.4f, kMagnet); disc(v3(78.5f, 20, -9), 4.5f, 1.4f, kMagnet);
    }

    // ── Jack in the tail curve, the cable looped round the strap button ──
    rlPushMatrix(); rlTranslatef(60.1f, -73.4f, -15); rlRotatef(-35, 0, 0, 1);
    box(v3(-0.4f, 0, 0), v3(1.6f, 24, 20), kChrome);
    rod(v3(0, 0, 0), v3(16, 0, 0), 3.2f, kChrome); rod(v3(16, 0, 0), v3(24, 0, 0), 5, kChrome); rod(v3(24, 0, 0), v3(42, 0, 0), 4.5f, kBlack);
    rlPopMatrix();
    {
        const V3 pts[] = { v3(97, -99, -15), v3(118, -125, -18), v3(85, -160, -24), v3(10, -145, -28), v3(-22, -112, -20), v3(-30, -101, -15),
                           v3(-70, -170, -30), v3(-120, -260, -50), v3(-230, -330, -65) };
        const int n = 9;
        V3 prev = pts[0];
        for (int k = 0; k + 1 < n; ++k)
            for (int j = 1; j <= 6; ++j) {   // Catmull-Rom through the points
                const float t = j / 6.f;
                const V3 p0 = pts[std::max(0, k - 1)], p1 = pts[k], p2 = pts[k + 1], p3 = pts[std::min(n - 1, k + 2)];
                const V3 p = (p1 * 2.f + (p2 - p0) * t + (p0 * 2.f - p1 * 5.f + p2 * 4.f - p3) * (t * t) + (p1 * 3.f - p0 - p2 * 3.f + p3) * (t * t * t)) * 0.5f;
                rod(prev, p, 2.6f, kCable, false); prev = p;
            }
    }

    // ── Inside (x-ray views): springs and rods ──
    if (S.xray) {
        // Main springs, the classic Floyd way: three long Inconel springs from the
        // bottom of the block forward to a claw, in a tunnel under the pickups
        // (non-magnetic, so the magnets above do not pull them). 3.6 N/mm together,
        // stretched 63 mm at rest: what the model's bridge runs on.
        const float clawY = -2 + 70 + 63;
        for (float x : { -14.f, 0.f, 14.f }) {
            const V3 hook = bridgePoint(v3(x, -2, -19), deg), claw = v3(x, clawY, -19);
            const V3 d = claw - hook; const float l = len(d);
            rlPushMatrix(); rlTranslatef(hook.x, hook.y, hook.z);
            const V3 dir = d * (1.f / l), y = v3(0, 1, 0), ax = cross(y, dir); const float sn = len(ax);
            if (sn > 1e-6f) rlRotatef(std::atan2(sn, g3::dot(y, dir)) * RAD2DEG, ax.x / sn, ax.y / sn, ax.z / sn);
            rlScalef(1, l, 1);
            draw(S.mainSpring, kInconel);
            rlPopMatrix();
        }
        box(v3(0, clawY + 2, -19), v3(42, 4, 12), kSteel);                                  // the claw
        for (float x : { -18.f, 18.f }) rod(v3(x, clawY + 2, -19), v3(x, clawY + 26, -19), 1.8f, kChrome);   // its two screws into the wood
        for (int s = 0; s < 6; ++s) {
            const float x = stringXSad(s), y = triggerY(s);
            // balance spring in the tail cassette, its tie to the saddle
            rlPushMatrix(); rlTranslatef(x, -80, -16); rlScalef(1, 28, 1); draw(S.balanceSpring, kInconel); rlPopMatrix();
            box(v3(x, -81.5f, -16), v3(9, 3, 12), kSteel); box(v3(x, -51, -16), v3(9, 2, 12), kSteel);
            rod(v3(x, -51, -16), v3(x, -35, 4), 0.9f, kChrome);
            // trigger spring under the force gear
            rlPushMatrix(); rlTranslatef(66, y - 3.3f, -21); rlRotatef(-90, 1, 0, 0); rlScalef(1, 10, 1); draw(S.triggerSpring, kBeCu); rlPopMatrix();
            // titanium rod: lever -> channel -> under the knife post -> up to the pivot line, with a guide every 25 mm
            const float z = -16 - s * 1.4f;
            const V3 pts[] = { v3(60, y, -11), v3(47.5f, y, z), v3(47.5f, 14, z), v3(x, 14, z), v3(x, 14, -1), v3(x, 10, 0) };
            for (int k = 0; k + 1 < 6; ++k) {
                rod(pts[k], pts[k + 1], 0.6f, kTitan);
                const float seg = len(pts[k + 1] - pts[k]);
                for (float u = 25; u < seg; u += 25) disc(pts[k] + (pts[k + 1] - pts[k]) * (u / seg) - v3(0, 0, 0.6f), 1.3f, 1.2f, kBrass);
            }
            // the crank on the block that turns rod travel into saddle travel
            const V3 a = bridgePoint(v3(x, 0, -20), deg), b2 = bridgePoint(v3(x, 0, 12), deg);
            rod(a, b2, 1.0f, kBrass);
        }
        // the AA drawer and the two boards
        box(v3(-105, 33, -23.5f), v3(54, 62, 1), kBlack);
        for (float y : { 10.5f, 26.f, 41.f, 56.f }) rod(v3(-130, y, -15), v3(-80, y, -15), 7.2f, kGreen);
        box(v3(-60, 43, -16), v3(28, 46, 1.6f), kGreen); box(v3(-81, -24, -16), v3(38, 32, 1.6f), kRed);
        rlDisableDepthMask();
        draw(S.body, kBody, bodyAlpha);
        rlEnableDepthMask();
    }
    drawStrings(L, time);
}

// ── Interaction ─────────────────────────────────────────────────────────────
int nearestString(float x, float y, float maxDist) {
    int best = -1; float bd = maxDist;
    for (int s = 0; s < 6; ++s) { const float d = std::fabs(x - stringX(s, y)); if (d < bd) { bd = d; best = s; } }
    return best;
}

void sendKnob(const char* name, float v) { const int i = findParam(name); if (i >= 0) send(i, v); }

struct Hotspot { std::string name; V3 c; float r; };
std::vector<Hotspot> hotspots(const fxui::GtrLive& L) {
    std::vector<Hotspot> h = {
        { "GAIN", v3(-62, 208, 9), 13 }, { "AMP", v3(-78, 178, 9), 13 }, { "SUS DRIVE", v3(-90, 146, 9), 13 }, { "SUS HARM", v3(-102, 112, 9), 13 },
        { "lever", v3(-62, 142 + (L.pickup - 1.5f) * 9.f + 2, 12), 7 }, { "rocker", v3(-94, 80, 3), 10 },
        { "P GAIN", v3(91, 110.5f, 3), 5 }, { "P AMP", v3(88, -6.5f, 3), 5 },
        { "bar", bridgePoint(v3(100, 132, 48), L.barDeg), 9 } };
    for (int s = 0; s < 6; ++s) {
        h.push_back({ std::string("trig") + (char)('0' + s), v3(58, triggerY(s), 8), 5.5f });
        h.push_back({ std::string("REACH ") + kNames[s], v3(66, triggerY(s) + 3.3f, 1), 3.2f });
        h.push_back({ std::string("FORCE ") + kNames[s], v3(66, triggerY(s) - 3.3f, 1), 3.2f });
    }
    return h;
}

void handleMouse(const fxui::GtrLive& L, bool inView) {
    const bool lp = IsMouseButtonPressed(MOUSE_BUTTON_LEFT), rp = IsMouseButtonPressed(MOUSE_BUTTON_RIGHT), mp = IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE);
    const bool ld = IsMouseButtonDown(MOUSE_BUTTON_LEFT), rd = IsMouseButtonDown(MOUSE_BUTTON_RIGHT), md = IsMouseButtonDown(MOUSE_BUTTON_MIDDLE);
    const V2 m = GetMousePosition();
    const V2 dm{ m.x - U.last.x, m.y - U.last.y };
    U.last = m;
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT), ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);

    // hover: the nearest hotspot on the ray
    U.hover.clear();
    std::string hit; float hitT = 1e9f;
    if (inView && gRayValid) for (const Hotspot& h : hotspots(L)) { const float t = hitSphere(gRay, h.c, h.r); if (t > 0 && t < hitT) { hitT = t; hit = h.name; } }
    int pianoKeyHit = -1;
    if (inView && gRayValid) {
        V3 p;
        if (hitPlaneZ(gRay, 2.f, p) && p.x > 84 && p.x < 107 && p.y > 13 && p.y < 104) {
            const float u = (104 - p.y) / 13.f;
            pianoKeyHit = -1;
            if (p.x > 93) {   // black keys reach further out
                static const float bAt[5] = { 0.5f, 1.5f, 3.5f, 4.5f, 5.5f }; static const int bk[5] = { 1, 3, 6, 8, 10 };
                for (int k = 0; k < 5; ++k) if (std::fabs(u - (bAt[k] + 0.5f)) < 0.27f) pianoKeyHit = bk[k];
            }
            if (pianoKeyHit < 0) { static const int wk[7] = { 0, 2, 4, 5, 7, 9, 11 }; pianoKeyHit = wk[std::clamp((int)u, 0, 6)]; }
        }
    }
    if (!hit.empty()) U.hover = hit;
    else if (pianoKeyHit >= 0) U.hover = "piano";

    // ── starting a drag ──
    if (inView && (lp || rp || mp) && U.drag == Drag::None) {
        U.start = m;
        V3 p;
        if (mp) U.drag = Drag::Pan;
        else if (lp && !hit.empty()) {
            if (hit == "bar") { U.drag = Drag::Bar; U.bar = L.barInput; }
            else if (hit == "lever") { sendKnob("PICKUP", (float)((L.pickup + 1) % 4)); }
            else if (hit == "rocker") { sendKnob("SUSTAIN", paramValue("SUSTAIN") >= 0.5f ? 0.f : 1.f); }
            else if (hit.rfind("trig", 0) == 0) { U.drag = Drag::Trigger; U.str = hit[4] - '0'; U.trig = L.s[U.str].trigger; }
            else { U.drag = Drag::Knob; U.param = findParam(hit.c_str()); U.knob0 = U.param >= 0 ? valueOf(U.param) : 0.f; }
        } else if (lp && pianoKeyHit >= 0) {
            U.drag = Drag::Piano; U.key = pianoKeyHit; pushCmd(fxui::GtrPianoKey, U.key, 1, 0.85f);
        } else if (gRayValid && hitPlaneZ(gRay, 10.f, p) && p.y > 160 && p.y < kScale - 1 && std::fabs(p.x) < neckHW(p.y) + 3) {
            const int s = nearestString(p.x, p.y, 6.f);
            if (s >= 0 && lp) {
                U.drag = Drag::Fret; U.str = s; U.startMm = kScale - p.y; U.startX = p.x;
                if (ctrl) pushCmd(fxui::GtrTap, s, 0, U.startMm); else pushCmd(fxui::GtrPress, s, 0, U.startMm);
            } else if (s >= 0 && rp) {   // pin / unpin a finger here
                auto& pins = U.pinned[(size_t)s];
                const float mm = kScale - p.y;
                int found = -1, freeF = -1;
                for (int f = 1; f < 4; ++f) { if (pins[(size_t)f] > 0 && std::fabs(pins[(size_t)f] - mm) < 8) found = f; if (pins[(size_t)f] <= 0 && freeF < 0) freeF = f; }
                if (found > 0) { pins[(size_t)found] = 0; pushCmd(fxui::GtrLift, s, found, 0.f); }
                else if (freeF > 0) { pins[(size_t)freeF] = mm; pushCmd(fxui::GtrPress, s, freeF, mm); }
            } else if (rp) U.drag = Drag::Orbit;
        } else if (gRayValid && hitPlaneZ(gRay, kZSad, p) && p.y > -6 && p.y < 160 && std::fabs(p.x) < 34) {
            if (lp) {
                U.drag = Drag::Strum; U.lastStrumY = p.x;
                const int s = nearestString(p.x, p.y, 2.6f);
                if (s >= 0) { if (shift) pushCmd(fxui::GtrPinchAt, s, 850, std::max(8.f, p.y)); else pushCmd(fxui::GtrPluckAt, s, 800, std::max(8.f, p.y)); }
            } else if (rp) { U.drag = Drag::Mute; pushCmd(fxui::GtrMute, -1, 0, 1.f); }
        } else if (rp) U.drag = Drag::Orbit;
    }

    // ── during a drag ──
    switch (U.drag) {
        case Drag::Orbit: S.yawGoal -= dm.x * 0.008f; S.pitchGoal = std::clamp(S.pitchGoal - dm.y * 0.008f, 0.05f, 3.09f); S.yaw = S.yawGoal; S.pitch = S.pitchGoal; break;
        case Drag::Pan: {
            const V3 f = norm(S.cam.target - S.cam.position), r = norm(cross(f, S.cam.up)), u = cross(r, f);
            const float k = S.dist * 0.0016f;
            S.tgtGoal = S.tgtGoal - r * (dm.x * k) + u * (dm.y * k); S.tgt = S.tgtGoal;
            break;
        }
        case Drag::Bar: {
            const float v = std::clamp(U.bar + (m.y - U.start.y) / 160.f, -1.f, 1.f);   // down = push (dive), up = pull
            pushCmd(fxui::GtrBar, 0, 1, v);
            break;
        }
        case Drag::Trigger: {
            const float v = std::clamp(U.trig - (m.y - U.start.y) / 70.f, -1.f, 1.f);    // up = pull (tight)
            pushCmd(fxui::GtrTrigger, U.str, 0, v);
            break;
        }
        case Drag::Knob: if (U.param >= 0) { const fxui::Param& p = g->params[U.param]; send(U.param, U.knob0 - (m.y - U.start.y) / 180.f * (p.hi - p.lo)); } break;
        case Drag::Fret: {
            V3 p;
            if (gRayValid && hitPlaneZ(gRay, 10.f, p)) {
                const float mm = std::clamp(kScale - p.y, 1.f, kScale - 170.f);
                if (shift) pushCmd(fxui::GtrBend, U.str, 0, std::clamp(p.x - U.startX, -22.f, 22.f) * (U.str < 3 ? -1.f : 1.f));   // shift: push sideways only
                else { pushCmd(fxui::GtrPress, U.str, 0, mm); pushCmd(fxui::GtrBend, U.str, 0, std::fabs(p.x - U.startX) > 2.f ? std::clamp(std::fabs(p.x - U.startX) - 2.f, 0.f, 22.f) : 0.f); }
            }
            break;
        }
        case Drag::Strum: {
            V3 p;
            if (gRayValid && hitPlaneZ(gRay, kZSad, p)) {
                for (int s = 0; s < 6; ++s) { const float x = stringX(s, p.y); if ((U.lastStrumY - x) * (p.x - x) < 0) pushCmd(fxui::GtrPluckAt, s, 750, std::max(8.f, p.y)); }
                U.lastStrumY = p.x;
            }
            break;
        }
        default: break;
    }

    // ── ending it ──
    if (U.drag != Drag::None && !ld && !rd && !md) {
        switch (U.drag) {
            case Drag::Bar: if (!U.barHold) pushCmd(fxui::GtrBar, 0, 0, 0.f); break;   // let go: it springs back
            case Drag::Trigger: if (!shift) pushCmd(fxui::GtrTrigger, U.str, 0, U.trigLatch[U.str]); else U.trigLatch[U.str] = L.s[U.str].trigger; break;   // shift-release: it stays
            case Drag::Fret: pushCmd(fxui::GtrBend, U.str, 0, 0.f); pushCmd(fxui::GtrLift, U.str, 0, 0.25f); break;
            case Drag::Piano: pushCmd(fxui::GtrPianoKey, U.key, 0, 0.f); break;
            case Drag::Mute: pushCmd(fxui::GtrMute, -1, 0, 0.f); break;
            default: break;
        }
        U.drag = Drag::None;
    }
    if (inView) {
        const float wheel = GetMouseWheelMove();
        if (wheel != 0) S.distGoal = std::clamp(S.distGoal * (wheel > 0 ? 0.88f : 1.14f), 12.f, 400.f);
    }
}

// ── Side panel (2D, design canvas) ──────────────────────────────────────────
float panelSlider(int id, Rectangle r, const char* label, float v, float lo, float hi, bool& changed, bool& released) {
    static int active = -1;
    text(label, r.x, r.y - 17, 13, kDim, -1);
    DrawRectangleRounded(Rectangle{ r.x, r.y + r.height * 0.5f - 3, r.width, 6 }, 1.f, 4, rgb(40, 38, 36));
    const float zero = r.x + r.width * (0 - lo) / (hi - lo), at = r.x + r.width * (v - lo) / (hi - lo);
    DrawRectangleRounded(Rectangle{ std::min(zero, at), r.y + r.height * 0.5f - 3, std::fabs(at - zero), 6 }, 1.f, 4, kAccent);
    DrawCircleV(Vector2{ at, r.y + r.height * 0.5f }, 7, rgb(240, 232, 214));
    changed = released = false;
    if (hit(r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) active = id;
    if (active == id) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { v = std::clamp(lo + (gMouse.x - r.x) / r.width * (hi - lo), lo, hi); changed = true; }
        else { active = -1; released = true; }
    }
    return v;
}

const char* contactName(int c) {
    switch (c) { case 1: return "fret"; case 2: return "on wire"; case 3: return "buzz"; case 4: return "fretless"; case 5: return "past board"; default: return "open"; }
}

void drawGuitarPanel(Rectangle P, const fxui::GtrLive& L) {
    DrawRectangleRounded(P, 0.02f, 6, rgb(20, 18, 17));
    float y = P.y + 12;
    text("STRINGS", P.x + 14, y, 15, kAccent, -1); y += 24;
    for (int s = 5; s >= 0; --s) {
        if (s >= L.count) continue;
        const fxui::GtrString& st = L.s[s];
        const bool on = st.active;
        DrawCircleV(Vector2{ P.x + 20, y + 8 }, 5, on ? kLive : rgb(40, 50, 42));
        const std::string n = midiName(midiOf(st.hz));
        const float cents = st.hz > 0 ? 1200.f * std::log2(st.hz / (440.f * std::pow(2.f, (midiOf(st.hz) - 69) / 12.f))) : 0.f;
        char b[96];
        sprintf_s(b, "%s %-4s %+3.0f c  %7.2f Hz", kNames[s], n.c_str(), cents, st.hz);
        text(b, P.x + 32, y, 14, on ? kInk : kDim, -1);
        sprintf_s(b, "%s%s %.0f N %.0f%%", st.fretted ? "" : "~", contactName(st.contact), st.tension, st.breakPct);
        text(b, P.x + P.width - 12, y, 13, st.contact == 3 ? rgb(255, 150, 90) : st.contact == 2 ? rgb(130, 190, 255) : kDim, 1);
        y += 19;
    }
    y += 6;
    text("FINGERS DOWN", P.x + 14, y, 15, kAccent, -1); y += 22;
    int lines = 0;
    for (int s = 5; s >= 0 && lines < 5; --s) {
        if (s >= L.count || L.s[s].fingerCount == 0) continue;
        std::string line = std::string(kNames[s]) + ":";
        for (int k = 0; k < L.s[s].fingerCount; ++k) {
            char b[40];
            const float fr = -12.f * std::log2(1.f - L.s[s].fingers[k] / kScale);
            sprintf_s(b, "  %.0f mm (fret %.1f)", L.s[s].fingers[k], fr);
            line += b;
        }
        if (L.s[s].bendMm > 0.3f) { char b[32]; sprintf_s(b, "  bend %.1f mm", L.s[s].bendMm); line += b; }
        text(line.c_str(), P.x + 18, y, 13, kInk, -1); y += 17; ++lines;
    }
    if (!lines) { text("none (all open)", P.x + 18, y, 13, kDim, -1); y += 17; }
    y += 8;
    char b[96];
    text("TREMOLO", P.x + 14, y, 15, kAccent, -1); y += 20;
    sprintf_s(b, "bridge %+.2f deg   springs %.0f N   strings %.0f N", L.barDeg, L.springN, L.pullN);
    text(b, P.x + 18, y, 13, kDim, -1); y += 32;
    bool ch, rel;
    const float barV = panelSlider(1000, Rectangle{ P.x + 18, y, P.width - 110, 18 }, "Bar  (- pull up  /  + push down)", U.barHold ? U.barHoldValue : L.barInput, -1, 1, ch, rel);
    if (ch) { U.barHold = true; U.barHoldValue = barV; pushCmd(fxui::GtrBar, 0, 1, barV); }
    if (pillButton(Rectangle{ P.x + P.width - 84, y - 6, 70, 26 }, U.barHold ? "Let go" : "Hold", U.barHold, kAccent)) {
        if (U.barHold) { U.barHold = false; pushCmd(fxui::GtrBar, 0, 0, 0.f); } else { U.barHold = true; U.barHoldValue = L.barInput; }
    }
    y += 40;
    for (int s = 5; s >= 0; --s) {
        if (s >= L.count) continue;
        char lb[48]; sprintf_s(lb, "%s trigger %+.0f%%  (saddle %+.2f mm)", kNames[s], L.s[s].trigger * 100, L.s[s].saddleMm);
        const float v = panelSlider(1001 + s, Rectangle{ P.x + 18, y, P.width - 40, 14 }, lb, U.trigLatch[s], -1, 1, ch, rel);
        if (ch) { U.trigLatch[s] = v; pushCmd(fxui::GtrTrigger, s, 0, v); }
        y += 34;
    }
    if (pillButton(Rectangle{ P.x + 18, y - 6, 120, 24 }, "Triggers to 0", false, kAccent)) for (int s = 0; s < 6; ++s) { U.trigLatch[s] = 0; pushCmd(fxui::GtrTrigger, s, 0, 0.f); }
    if (pillButton(Rectangle{ P.x + 148, y - 6, 120, 24 }, "Lift all fingers", false, kAccent)) for (int s = 0; s < 6; ++s) { U.pinned[(size_t)s] = {}; pushCmd(fxui::GtrLiftAll, s, 0, 0.f); }
}

// ── The parts strip: each control of the guitar on its own, as it is modelled ──
// No plates, no amp faces: the real knob, lever, rocker, trigger and gears,
// each in its own small 3D view, dragged or clicked like on the guitar.
struct Part {
    enum Kind { Knob, Lever, Rocker, Trigger, Gear } kind;
    const char* param;   // Knob / Gear: the parameter it turns
    int s;               // Trigger / Gear: the string
    Rectangle r;         // design canvas
    const char* label;
};
struct PartRT { RenderTexture2D rt{}; int w = 0, h = 0; };
std::vector<PartRT> gPartRT;
int gPartActive = -1;
float gPartStart = 0, gPartV0 = 0;
float gPartTrig[6] = {};

float paramT(const char* name) {   // 0..1 across the parameter's range
    const int i = findParam(name);
    if (i < 0) return 0.f;
    const fxui::Param& q = g->params[i];
    return (valueOf(i) - q.lo) / std::max(1e-6f, q.hi - q.lo);
}

// Draws one part into its own texture, then onto the canvas. Called with Mode2D open; leaves it open.
void renderPart(int slot, const Part& p, const fxui::GtrLive& L, bool hot) {
    if ((int)gPartRT.size() <= slot) gPartRT.resize((size_t)slot + 1);
    PartRT& R = gPartRT[(size_t)slot];
    const int w = std::max(16, (int)(p.r.width * gCam.zoom) * 2), h = std::max(16, (int)(p.r.height * gCam.zoom) * 2);
    if (w != R.w || h != R.h) {
        if (R.rt.id) UnloadRenderTexture(R.rt);
        R.rt = LoadRenderTexture(w, h); R.w = w; R.h = h;
        SetTextureFilter(R.rt.texture, TEXTURE_FILTER_BILINEAR);
    }
    Camera3D c{}; c.up = v3(0, 0, 1); c.fovy = 30; c.projection = CAMERA_PERSPECTIVE;
    switch (p.kind) {   // mm: each part sits at the origin
        case Part::Knob:    c.target = v3(0, 0, 7);  c.position = v3(0, -58, 66); break;
        case Part::Lever:   c.target = v3(2, 0, 5);  c.position = v3(46, -44, 58); break;
        case Part::Rocker:  c.target = v3(2, 0, 2);  c.position = v3(28, -34, 38); break;
        case Part::Trigger: c.target = v3(0, 0, 6.5f); c.position = v3(17, -22, 17); break;
        case Part::Gear:    c.target = v3(0, 0, 1);  c.position = v3(0, -11, 13); break;
    }
    EndMode2D();
    BeginTextureMode(R.rt);
    ClearBackground(Color{ 0, 0, 0, 0 });
    BeginMode3D(c);
    SetShaderValue(S.sh, S.locView, &c.position, SHADER_UNIFORM_VEC3);
    rlDisableBackfaceCulling();
    switch (p.kind) {
        case Part::Knob:    drawKnob(v3(0, 0, 0), paramT(p.param), kBrass); break;
        case Part::Lever:   drawLever(v3(0, 0, 0), L.pickup); break;
        case Part::Rocker:  drawRocker(v3(0, 0, 0), L.sustainOn != 0); break;
        case Part::Trigger: drawTriggerBlade(v3(0, 0, 0), p.s < L.count ? L.s[p.s].trigger : 0.f); break;
        case Part::Gear:    drawGear(v3(0, 0, 0), paramT(p.param), std::strncmp(p.param, "REACH", 5) == 0 ? kBrass : kChrome); break;
    }
    rlEnableBackfaceCulling();
    EndMode3D();
    EndTextureMode();
    BeginMode2D(gCam);
    if (hot) DrawRectangleRounded(p.r, 0.18f, 8, rgb(255, 255, 255, 14));
    DrawTexturePro(R.rt.texture, Rectangle{ 0, 0, (float)w, -(float)h }, p.r, Vector2{ 0, 0 }, 0, WHITE);
}

std::string partValue(const Part& p, const fxui::GtrLive& L) {
    char b[48];
    switch (p.kind) {
        case Part::Knob:    sprintf_s(b, "%.1f", paramT(p.param) * 10.f); return b;
        case Part::Lever:   { static const char* n[4] = { "bridge H", "single", "Sus", "neck H" }; return n[std::clamp(L.pickup, 0, 3)]; }
        case Part::Rocker:  return L.sustainOn ? "on" : "off";
        case Part::Trigger: sprintf_s(b, "%+.0f%%", (p.s < L.count ? L.s[p.s].trigger : 0.f) * 100); return b;
        case Part::Gear: {
            const int i = findParam(p.param);
            if (std::strncmp(p.param, "REACH", 5) == 0) sprintf_s(b, "%.2f mm", i >= 0 ? valueOf(i) : 0.f);
            else sprintf_s(b, "%.1f N", i >= 0 ? valueOf(i) : 0.f);
            return b;
        }
    }
    return "";
}

void drawPartsStrip(const fxui::GtrLive& L, Rectangle A) {
    std::vector<Part> parts;
    const float top = A.y + 22, H = 120, W = 92;
    float x = A.x;
    auto group = [&](const char* name, float x0, float x1) {
        text(name, x0, A.y, 14, kAccent, -1);
        DrawLineEx(Vector2{ x0 + MeasureTextEx(gFont, name, 14, 0.84f).x + 10, A.y + 8 }, Vector2{ x1, A.y + 8 }, 1.f, rgb(70, 60, 44));
    };
    const float gx = x;
    static const char* knobs[4][2] = { { "GAIN", "Gain" }, { "AMP", "Amp" }, { "SUS DRIVE", "Sus drive" }, { "SUS HARM", "Sus harmonic" } };
    for (auto& k : knobs) { parts.push_back({ Part::Knob, k[0], 0, Rectangle{ x, top, W, H }, k[1] }); x += W + 4; }
    parts.push_back({ Part::Lever, nullptr, 0, Rectangle{ x, top, W, H }, "Pickup lever" }); x += W + 4;
    parts.push_back({ Part::Rocker, nullptr, 0, Rectangle{ x, top, W, H }, "Sustain" }); x += W;
    group("GUITAR", gx, x);
    x += 24;
    const float px = x;
    parts.push_back({ Part::Knob, "P GAIN", 0, Rectangle{ x, top, W * 0.85f, H }, "Piano gain" }); x += W * 0.85f + 4;
    parts.push_back({ Part::Knob, "P AMP", 0, Rectangle{ x, top, W * 0.85f, H }, "Piano amp" }); x += W * 0.85f;
    group("PIANO", px, x);
    {   // octave: two small buttons under the piano knobs
        const float oct = paramValue("OCTAVE");
        char b[24]; sprintf_s(b, "octave %+d", (int)std::lround(oct));
        const float cx = (px + x) * 0.5f, by = top + H + 40;
        text(b, cx, by + 2, 13, kDim);
        if (pillButton(Rectangle{ cx - 76, by, 24, 22 }, "-", false, kAccent)) sendKnob("OCTAVE", std::round(oct) - 1);
        if (pillButton(Rectangle{ cx + 52, by, 24, 22 }, "+", false, kAccent)) sendKnob("OCTAVE", std::round(oct) + 1);
    }
    x += 24;
    const float tx = x, TW = (A.x + A.width - x) / 6.f, TH = H * 0.7f;
    static std::string reach[6], force[6];
    for (int s = 5; s >= 0; --s) {   // high e first, as they sit on the body from the bridge up
        reach[s] = std::string("REACH ") + kNames[s]; force[s] = std::string("FORCE ") + kNames[s];
        parts.push_back({ Part::Trigger, nullptr, s, Rectangle{ x, top, TW, TH }, kNames[s] });
        parts.push_back({ Part::Gear, reach[s].c_str(), s, Rectangle{ x + 2, top + TH + 16, TW * 0.5f - 3, H * 0.44f }, "reach" });
        parts.push_back({ Part::Gear, force[s].c_str(), s, Rectangle{ x + TW * 0.5f + 1, top + TH + 16, TW * 0.5f - 3, H * 0.44f }, "force" });
        x += TW;
    }
    group("TRIGGERS", tx, x);

    // input
    const bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    int hot = -1;
    for (size_t k = 0; k < parts.size(); ++k) if (gPartActive < 0 && hit(parts[k].r)) hot = (int)k;
    if (hot >= 0 && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        const Part& p = parts[(size_t)hot];
        if (p.kind == Part::Lever) sendKnob("PICKUP", (float)((L.pickup + 1) % 4));
        else if (p.kind == Part::Rocker) sendKnob("SUSTAIN", paramValue("SUSTAIN") >= 0.5f ? 0.f : 1.f);
        else {
            gPartActive = hot; gPartStart = gMouse.y;
            gPartV0 = p.kind == Part::Trigger ? (p.s < L.count ? L.s[p.s].trigger : 0.f) : valueOf(std::max(0, findParam(p.param)));
        }
    }
    if (hot >= 0 && GetMouseWheelMove() != 0 && (parts[(size_t)hot].kind == Part::Knob || parts[(size_t)hot].kind == Part::Gear)) {
        const int i = findParam(parts[(size_t)hot].param);
        if (i >= 0) send(i, valueOf(i) + GetMouseWheelMove() * 0.02f * (g->params[i].hi - g->params[i].lo));
    }
    if (gPartActive >= 0 && gPartActive < (int)parts.size()) {
        const Part& p = parts[(size_t)gPartActive];
        const float dy = gPartStart - gMouse.y;   // up = more
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
            if (p.kind == Part::Trigger) pushCmd(fxui::GtrTrigger, p.s, 0, std::clamp(gPartV0 + dy / 60.f, -1.f, 1.f));
            else { const int i = findParam(p.param); if (i >= 0) send(i, gPartV0 + dy / (shift ? 600.f : 150.f) * (g->params[i].hi - g->params[i].lo)); }
        } else {
            if (p.kind == Part::Trigger) {   // a trigger springs back, unless shift keeps it where it is
                if (shift) gPartTrig[p.s] = L.s[p.s].trigger;
                pushCmd(fxui::GtrTrigger, p.s, 0, gPartTrig[p.s]);
            }
            gPartActive = -1;
        }
    }

    // draw
    for (size_t k = 0; k < parts.size(); ++k) {
        const Part& p = parts[k];
        renderPart((int)k, p, L, (int)k == hot || (int)k == gPartActive);
        const float cx = p.r.x + p.r.width * 0.5f;
        if (p.kind == Part::Gear) {
            text(partValue(p, L).c_str(), cx, p.r.y + p.r.height - 4, 11, kAccent);   // mm = reach, N = force
        } else if (p.kind == Part::Trigger) {
            text((std::string(p.label) + " trigger  " + partValue(p, L)).c_str(), cx, p.r.y + p.r.height - 2, 12, kInk);
        } else {
            text(p.label, cx, p.r.y + p.r.height + 2, 13, kInk);
            text(partValue(p, L).c_str(), cx, p.r.y + p.r.height + 19, 12, kAccent);
        }
    }
    if (hot >= 0) {
        const Part& p = parts[(size_t)hot];
        const char* tip = p.kind == Part::Lever ? "Click: next pickup" : p.kind == Part::Rocker ? "Click: sustain on / off" :
                          p.kind == Part::Trigger ? "Drag up to pull (sharp), down to push (flat). Shift on release keeps it" :
                          p.kind == Part::Gear ? "Drag up / down: reach = how far it bends, force = how hard it is to push" : "Drag up / down (shift: fine), or the wheel";
        text(tip, A.x + A.width, A.y, 13, rgb(255, 225, 150), 1);
    }
}

void drawGuitar3D() {
    buildScene();
    const fxui::GtrLive& L = g->gtr;
    const Rectangle V{ 0, 46, 1100, 576 };   // the 3D view, design canvas
    // view buttons
    static const char* names[] = { "Whole", "Body", "Bridge", "Triggers", "Back", "Inside", "Neck end" };
    for (int k = 0; k < 7; ++k) if (pillButton(Rectangle{ 10.f + k * 104.f, 8, 98, 30 }, names[k], U.view == k, kAccent)) setView(k);
    // the render target follows the window's real pixels
    const int W = std::max(64, (int)(V.width * gCam.zoom) * 2), H = std::max(64, (int)(V.height * gCam.zoom) * 2);   // 2x: drawn at half size = 4 samples a pixel
    if (W != S.rtW || H != S.rtH) {
        if (S.rt.id) UnloadRenderTexture(S.rt);
        S.rt = LoadRenderTexture(W, H); S.rtW = W; S.rtH = H;
        SetTextureFilter(S.rt.texture, TEXTURE_FILTER_BILINEAR);
    }
    // camera
    const float k = 1.f - std::exp(-GetFrameTime() * 7.f);
    S.yaw += (S.yawGoal - S.yaw) * k; S.pitch += (S.pitchGoal - S.pitch) * k; S.dist += (S.distGoal - S.dist) * k;
    S.tgt = S.tgt + (S.tgtGoal - S.tgt) * k;
    S.cam.target = S.tgt;
    S.cam.position = S.tgt + v3(std::sin(S.pitch) * std::cos(S.yaw), std::sin(S.pitch) * std::sin(S.yaw), std::cos(S.pitch)) * S.dist;
    S.cam.up = v3(0, 0, 1); S.cam.fovy = 34; S.cam.projection = CAMERA_PERSPECTIVE;
    // the mouse ray, in mm
    const bool inView = CheckCollisionPointRec(gMouse, V);
    gRayValid = inView || U.drag != Drag::None;
    if (gRayValid) gRay = makeRay(V2{ (gMouse.x - V.x) / V.width * W, (gMouse.y - V.y) / V.height * H }, (float)W, (float)H);
    handleMouse(L, inView);

    EndMode2D();
    BeginTextureMode(S.rt);
    ClearBackground(rgb(26, 25, 27));
    DrawRectangleGradientV(0, 0, W, H, rgb(44, 42, 46), rgb(14, 13, 14));
    BeginMode3D(S.cam);
    const V3 eye = S.cam.position * 10.f;
    SetShaderValue(S.sh, S.locView, &eye, SHADER_UNIFORM_VEC3);
    rlDisableBackfaceCulling();
    rlPushMatrix(); rlScalef(0.1f, 0.1f, 0.1f);
    drawGuitarScene(L, GetTime());
    rlPopMatrix();
    rlEnableBackfaceCulling();
    EndMode3D();
    EndTextureMode();
    BeginMode2D(gCam);
    DrawTexturePro(S.rt.texture, Rectangle{ 0, 0, (float)W, -(float)H }, V, Vector2{ 0, 0 }, 0, WHITE);
    DrawRectangleLinesEx(V, 1, rgb(60, 56, 50));

    // hover label + help
    if (!U.hover.empty()) {
        std::string t = U.hover;
        if (t == "bar") t = "Tremolo bar: drag down to dive, up to pull";
        else if (t.rfind("trig", 0) == 0) t = std::string(kNames[t[4] - '0']) + " trigger: drag up to pull (sharp), down to push (flat). Shift on release keeps it";
        else if (t == "lever") t = "Pickup lever: click for the next one";
        else if (t == "rocker") t = "Sustain on / off";
        else if (t == "piano") t = "Mini piano: click and hold a key";
        else t += ": drag up / down";
        text(t.c_str(), V.x + 12, V.y + V.height - 26, 15, rgb(255, 225, 150), -1);
    }
    text("Neck: hold to fret, drag along to slide, sideways to bend, ctrl to tap, right-click to pin.  Body: click a string to pick (shift: pinch), drag to strum, right-hold to mute.  Right-drag turns, wheel zooms.",
         10, V.y + V.height + 6, 13, kDim, -1);
    drawGuitarPanel(Rectangle{ 1108, 8, 384, 614 }, L);
    drawPartsStrip(L, Rectangle{ 10, 650, GuitarW - 20, 206 });
}

} // namespace g3

void drawGuitar() { g3::drawGuitar3D(); }
