#include "Mouth3D.h"
#include "MouthBody.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GLFW/glfw3.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#ifdef _OPENMP
#include <omp.h>
#endif

namespace {
// Physical cores (not hyperthreads): the tissue solver's parallel loops scale
// to the physical cores and no further, and idle OpenMP workers spin.
int physicalCores() {
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &len);
    std::vector<char> buf(len);
    if (!len || !GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)buf.data(), &len)) return 1;
    int n = 0;
    for (DWORD off = 0; off < len; ++n) off += ((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(buf.data() + off))->Size;
    return std::max(1, n);
}
}

using namespace hotstuff;

// ── Minimal GL 3.0 loader (the context belongs to the panel's GLFW window) ──
namespace {
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
#define HS_GL_FUNCS(X) \
    X(GLuint, glCreateShader, (GLenum)) X(void, glShaderSource, (GLuint, GLsizei, const GLchar* const*, const GLint*)) \
    X(void, glCompileShader, (GLuint)) X(void, glGetShaderiv, (GLuint, GLenum, GLint*)) \
    X(void, glGetShaderInfoLog, (GLuint, GLsizei, GLsizei*, GLchar*)) X(GLuint, glCreateProgram, (void)) \
    X(void, glAttachShader, (GLuint, GLuint)) X(void, glLinkProgram, (GLuint)) X(void, glGetProgramiv, (GLuint, GLenum, GLint*)) \
    X(void, glBindAttribLocation, (GLuint, GLuint, const GLchar*)) X(void, glUseProgram, (GLuint)) \
    X(GLint, glGetUniformLocation, (GLuint, const GLchar*)) X(void, glUniformMatrix4fv, (GLint, GLsizei, GLboolean, const GLfloat*)) \
    X(void, glUniform3f, (GLint, GLfloat, GLfloat, GLfloat)) X(void, glUniform1f, (GLint, GLfloat)) \
    X(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(void, glGenVertexArrays, (GLsizei, GLuint*)) X(void, glBindVertexArray, (GLuint)) X(void, glGenBuffers, (GLsizei, GLuint*)) \
    X(void, glBindBuffer, (GLenum, GLuint)) X(void, glBufferData, (GLenum, GLsizeiptr, const void*, GLenum)) \
    X(void, glVertexAttribPointer, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void*)) \
    X(void, glEnableVertexAttribArray, (GLuint)) X(void, glGenFramebuffers, (GLsizei, GLuint*)) \
    X(void, glBindFramebuffer, (GLenum, GLuint)) X(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint)) \
    X(void, glGenRenderbuffers, (GLsizei, GLuint*)) X(void, glBindRenderbuffer, (GLenum, GLuint)) \
    X(void, glRenderbufferStorageMultisample, (GLenum, GLsizei, GLenum, GLsizei, GLsizei)) \
    X(void, glFramebufferRenderbuffer, (GLenum, GLenum, GLenum, GLuint)) X(GLenum, glCheckFramebufferStatus, (GLenum)) \
    X(void, glBlitFramebuffer, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
    X(void, glDeleteFramebuffers, (GLsizei, const GLuint*)) X(void, glDeleteRenderbuffers, (GLsizei, const GLuint*)) \
    X(void, glDeleteBuffers, (GLsizei, const GLuint*)) X(void, glDeleteVertexArrays, (GLsizei, const GLuint*)) \
    X(void, glDeleteProgram, (GLuint)) X(void, glUniform1i, (GLint, GLint)) X(void, glActiveTexture, (GLenum)) \
    X(void, glTexImage3D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*))
#define HS_DECL(ret, name, args) typedef ret(APIENTRY* PFN_##name) args; PFN_##name p_##name = nullptr;
HS_GL_FUNCS(HS_DECL)

constexpr GLenum kVERTEX_SHADER = 0x8B31, kFRAGMENT_SHADER = 0x8B30, kCOMPILE_STATUS = 0x8B81, kLINK_STATUS = 0x8B82,
    kARRAY_BUFFER = 0x8892, kELEMENT_ARRAY_BUFFER = 0x8893, kDYNAMIC_DRAW = 0x88E8, kFRAMEBUFFER = 0x8D40,
    kREAD_FRAMEBUFFER = 0x8CA8, kDRAW_FRAMEBUFFER = 0x8CA9, kRENDERBUFFER = 0x8D41, kCOLOR_ATTACHMENT0 = 0x8CE0,
    kDEPTH_ATTACHMENT = 0x8D00, kFRAMEBUFFER_COMPLETE = 0x8CD5, kDEPTH_COMPONENT24 = 0x81A6, kRGBA8 = 0x8058,
    kFRAMEBUFFER_BINDING = 0x8CA6, kVERTEX_ARRAY_BINDING = 0x85B5, kCURRENT_PROGRAM = 0x8B8D, kCLAMP_TO_EDGE = 0x812F;

bool loadGL() {
    bool ok = true;
#define HS_LOAD(ret, name, args) p_##name = (PFN_##name)glfwGetProcAddress(#name); ok = ok && p_##name;
    HS_GL_FUNCS(HS_LOAD)
    return ok;
}

// ── Math ──────────────────────────────────────────────────────────────────
struct V3 { float x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 norm(V3 a) { float l = std::sqrt(dot(a, a)); return l > 1e-9f ? a * (1.f / l) : V3{0, 0, 1}; }
V3 lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }
struct M4 { float m[16]; };
M4 mul(const M4& a, const M4& b) {
    M4 r{}; for (int c = 0; c < 4; ++c) for (int rr = 0; rr < 4; ++rr) { float s = 0; for (int k = 0; k < 4; ++k) s += a.m[k * 4 + rr] * b.m[c * 4 + k]; r.m[c * 4 + rr] = s; }
    return r;
}
M4 perspective(float fovy, float aspect, float n, float f) {
    float t = 1.f / std::tan(fovy / 2); M4 r{};
    r.m[0] = t / aspect; r.m[5] = t; r.m[10] = (f + n) / (n - f); r.m[11] = -1; r.m[14] = 2 * f * n / (n - f);
    return r;
}
M4 lookAt(V3 eye, V3 at, V3 up) {
    V3 f = norm(at - eye), s = norm(cross(f, up)), u = cross(s, f); M4 r{};
    r.m[0] = s.x; r.m[4] = s.y; r.m[8] = s.z; r.m[1] = u.x; r.m[5] = u.y; r.m[9] = u.z;
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[12] = -dot(s, eye); r.m[13] = -dot(u, eye); r.m[14] = dot(f, eye); r.m[15] = 1;
    return r;
}

// ── Mesh builder: pos, normal, material ───────────────────────────────────
enum Mat { LIPS = 0, TEETH = 1, TONGUE = 2, SKIN = 3, CAVITY = 4, GUM = 5 };
struct Vtx { float px, py, pz, nx, ny, nz, mat, u, v, rx, ry, rz; };
struct Mesh {
    std::vector<Vtx> v; std::vector<uint32_t> idx;
    void clear() { v.clear(); idx.clear(); }
    // Parametric grid, normals from the surface derivatives.
    template <class F> void grid(int nu, int nv, Mat mat, bool flip, F f) {
        uint32_t base = (uint32_t)v.size();
        std::vector<V3> P((size_t)(nu + 1) * (nv + 1));
        for (int j = 0; j <= nv; ++j) for (int i = 0; i <= nu; ++i) P[(size_t)j * (nu + 1) + i] = f((float)i / nu, (float)j / nv);
        auto at = [&](int i, int j) { i = std::clamp(i, 0, nu); j = std::clamp(j, 0, nv); return P[(size_t)j * (nu + 1) + i]; };
        for (int j = 0; j <= nv; ++j) for (int i = 0; i <= nu; ++i) {
            V3 du = at(i + 1, j) - at(i - 1, j), dv = at(i, j + 1) - at(i, j - 1);
            V3 n = norm(cross(du, dv)); if (flip) n = n * -1.f;
            V3 p = at(i, j);
            v.push_back({p.x, p.y, p.z, n.x, n.y, n.z, (float)mat, (float)i / nu, (float)j / nv, p.x, p.y, p.z});
        }
        for (int j = 0; j < nv; ++j) for (int i = 0; i < nu; ++i) {
            uint32_t a = base + j * (nu + 1) + i, b = a + 1, c = a + (nu + 1), d = c + 1;
            idx.insert(idx.end(), {a, b, d, a, d, c});
        }
    }
};

const char* kFSDepth = R"(#version 130
out vec4 oColor; void main() { oColor = vec4(0.0); }
)";
const char* kVS = R"(#version 130
invariant gl_Position;
in vec3 aPos; in vec3 aNrm; in float aMat; in vec2 aUV; in vec3 aRest;
uniform mat4 uMVP;
uniform vec4 uJaw;   // cos, sin, hinge y, hinge z; on the lower teeth only (else 1, 0, 0, 0)
out vec3 vPos; out vec3 vNrm; out float vMat; out vec2 vUV; out vec3 vRest;
void main() {
    vec2 r = aPos.yz - uJaw.zw;
    vec3 P = vec3(aPos.x, uJaw.z + r.x * uJaw.x - r.y * uJaw.y, uJaw.w + r.x * uJaw.y + r.y * uJaw.x);
    vNrm = vec3(aNrm.x, aNrm.y * uJaw.x - aNrm.z * uJaw.y, aNrm.y * uJaw.y + aNrm.z * uJaw.x);
    vPos = P; vMat = aMat; vUV = aUV; vRest = aRest; gl_Position = uMVP * vec4(P, 1.0);
}
)";
// Physically based "beauty shot" shading:
//  * GGX specular + Schlick Fresnel, energy-aware clear-coat (lipstick gloss,
//    saliva on tongue/gums, enamel on teeth);
//  * a procedural studio environment (big softbox, strip lights, warm floor
//    bounce) used for BOTH the specular reflections and the diffuse fill;
//  * subsurface: wrapped diffuse with per-channel softened normals (red light
//    travels furthest in tissue, Chabert et al. 2006) and back-lit translucency;
//  * micro-detail: vertical lip lines that break the gloss, wet sparkles,
//    tongue papillae and a median groove, enamel translucency at the edge;
//  * filmic tone curve.
const char* kFS = R"(#version 130
in vec3 vPos; in vec3 vNrm; in float vMat; in vec2 vUV; in vec3 vRest;
uniform vec3 uEye; uniform float uFront; uniform float uAsset; uniform vec4 uLipBox;
out vec4 oColor;
const float PI = 3.14159265;
uniform sampler3D uNoise;
// Value noise from one filtered lookup in a tiling random volume (8 sin() hashes per call before).
float vnoise(vec2 p) { return texture(uNoise, vec3(p, 7.5) / 32.0).r; }
float fbm(vec2 p) { float a = 0.5, s = 0.0; for (int i = 0; i < 4; ++i) { s += a * vnoise(p); p *= 2.03; a *= 0.5; } return s; }
// 3-D value noise on the REST position: texture is painted on the flesh and moves with it.
float vnoise3(vec3 p) { return texture(uNoise, p / 32.0).r; }
float fbm3(vec3 p) { float a = 0.5, s = 0.0; for (int i = 0; i < 4; ++i) { s += a * vnoise3(p); p *= 2.03; a *= 0.5; } return s; }
vec3 bump3(vec3 p, float eps) { float c = vnoise3(p); return vec3(vnoise3(p + vec3(eps, 0, 0)) - c, vnoise3(p + vec3(0, eps, 0)) - c, vnoise3(p + vec3(0, 0, eps)) - c) / eps; }
float D_ggx(float nh, float r) { float a = r * r, a2 = a * a, d = nh * nh * (a2 - 1.0) + 1.0; return a2 / (PI * d * d); }
float V_smith(float nv, float nl, float r) { float k = (r + 1.0) * (r + 1.0) / 8.0; return 1.0 / ((nv * (1.0 - k) + k) * (nl * (1.0 - k) + k) * 4.0); }
float F_schlick(float f0, float vh) { return f0 + (1.0 - f0) * pow(1.0 - vh, 5.0); }
vec3 envSpec(vec3 R, float rough) {
    // Studio: large overhead softbox, two vertical strips, dark walls, warm floor bounce.
    float soft = 0.08 + rough * 0.5;
    vec3 c = vec3(0.012, 0.009, 0.01);
    c += vec3(3.4, 3.3, 3.2) * smoothstep(0.62 - soft, 0.72 + soft, R.y) * (1.0 - smoothstep(0.35, 0.6 + soft, abs(R.x))) * smoothstep(-0.1 - soft, 0.3, R.z);
    c += vec3(2.2, 2.1, 2.05) * smoothstep(0.86 - soft, 0.95, abs(R.x)) * (1.0 - smoothstep(0.25, 0.6 + soft, abs(R.y)));
    c += vec3(0.25, 0.12, 0.10) * smoothstep(0.0, -0.6, R.y);
    return c;
}
vec3 envDiffuse(vec3 N) {
    return mix(vec3(0.10, 0.06, 0.06), vec3(0.55, 0.53, 0.52), smoothstep(-0.6, 0.9, N.y)) + vec3(0.12) * max(N.z, 0.0);
}
void main() {
    vec3 Ng = normalize(vNrm), V = normalize(uEye - vPos);
    if (dot(Ng, V) < 0.0) Ng = -Ng;
    int m = int(vMat + 0.5);
    if (m == 3 && uAsset > 0.5) { oColor = vec4(0.035, 0.02, 0.028, 1.0); return; }   // face around the lips: the background black
    if (false) {                                                // (per-frame lip cut-out removed: geometry hides the teeth)
        vec2 c = vec2(0.5 * (uLipBox.x + uLipBox.y), 0.5 * (uLipBox.z + uLipBox.w));
        vec2 r = vec2(0.5 * (uLipBox.y - uLipBox.x), 0.5 * (uLipBox.w - uLipBox.z));
        vec2 q = (vPos.xy - c) / max(r, vec2(0.1));
        if (dot(q, q) > 1.0) discard;
    }
    // The lining between lips and teeth (vestibule) is never seen in front of the
    // crowns: draw the inner wall only behind the plane of the front teeth.
    // (No cut-away: the lining is real tissue now and sits where it belongs.)
    vec3 albedo = vec3(0.5); float rough = 0.5, coat = 0.0, coatRough = 0.05, sss = 0.0, spec = 0.04;
    vec3 Nb = Ng, Nc = Ng;
    float ao = clamp(1.0 + (vPos.z - uFront) * 0.55, 0.08, 1.0);
    // Inside the mouth light dies fast: front teeth bright, molars nearly black.
    // Deeper in the mouth less light reaches: soft falloff, never black.
    if (uAsset > 0.5 && (m == 1 || m == 5)) { float d = clamp(1.0 + (vPos.z + 1.0) * 0.35, 0.0, 1.0); ao = 0.35 + 0.65 * d; }
    float bg = 0.0;
    // Skin (around the lips and the face mask): warm light skin, fine pores,
    // soft sheen -- the face the lips sit in (lips floating in black read as CG).
    // Warm skin, a little flushed toward the lips (thin skin over blood), with
    // blotchy tone variation and fine pores -- even, pale skin reads as porcelain.
    if (m == 3) {
        float flush = 1.0 - smoothstep(0.4, 2.2, length(vRest.xy * vec2(0.55, 1.0)));
        vec3 skinAlb = mix(vec3(0.56, 0.34, 0.26), vec3(0.56, 0.27, 0.22), 0.45 * flush)
                     * (0.90 + 0.14 * fbm3(vRest * 4.0)) * (0.96 + 0.06 * vnoise3(vRest * 90.0));
        albedo = skinAlb;
        Nb = normalize(Ng + 0.006 * bump3(vRest * 90.0, 0.2));
        rough = 0.48; coat = 0.12; coatRough = 0.25; sss = 0.7; spec = 0.028; ao = 1.0;
    } else if (m == 0) {
        float lipness = uAsset > 0.5 ? smoothstep(0.3, 0.7, vUV.x) : 1.0;
        // Only the lips: the skin around them fades softly into the dark (~1-4 mm).
        bg = uAsset > 0.5 ? smoothstep(0.08, 0.26, vUV.y) : 1.0 - lipness;
        vec3 R0 = vRest;
        // Natural rose-berry lips: darker toward the corners and the wet inner
        // line, lighter on the full centre, with fine vertical lip lines.
        float corner = smoothstep(1.6, 2.5, abs(R0.x));
        float inner = 1.0 - smoothstep(0.0, 0.25, abs(R0.y - 0.04));
        float lines = fbm3(vec3(R0.x * 55.0, R0.y * 4.0, R0.z * 55.0));
        albedo = vec3(0.30, 0.040, 0.058) * (1.0 - 0.28 * corner) * (1.0 - 0.15 * inner) * (0.80 + 0.36 * lines);
        albedo = mix(vec3(0.30, 0.04, 0.05), albedo, lipness);              // lip border -> shadow tone (fades into the dark)
        albedo *= 0.93 + 0.14 * fbm3(R0 * 4.0);
        // Fine vertical lip creases: stretched noise (painted at rest, follows the tissue);
        // they only roughen the gloss a little -- no stripes.
        float crease = fbm3(vec3(R0.x * 26.0, R0.y * 3.0, R0.z * 26.0));
        vec3 bmp = bump3(vec3(R0.x * 26.0, R0.y * 3.0, R0.z * 26.0), 0.15);
        Nb = normalize(Ng + mix(0.006, 0.022, lipness) * bmp);
        Nc = normalize(Ng + mix(0.003, 0.010, lipness) * bmp);
        rough = mix(0.48, 0.38, lipness); coat = mix(0.12, 1.0, lipness) * (0.85 + 0.15 * crease); coatRough = mix(0.25, 0.018 + 0.03 * crease, lipness);
        sss = mix(0.7, 0.6, lipness); ao = 1.0; spec = mix(0.028, 0.04, lipness);
    } else if (m == 1) {               // teeth: ivory body, translucent edge, enamel gloss
        float edgeT = uAsset > 0.5 ? 1.0 - smoothstep(0.0, 0.5, abs(vPos.y + 0.12)) : 0.0;
        albedo = vec3(0.90, 0.87, 0.80) * (0.95 + 0.08 * vnoise(vPos.xy * 25.0));
        albedo = mix(albedo, vec3(0.74, 0.79, 0.86), 0.5 * edgeT);
        rough = 0.25; coat = 0.8; coatRough = 0.045; sss = 0.5; spec = 0.05;
        if (vUV.x > 0.5) {             // sculpted teeth with baked data: clean bright enamel,
            float shadow = vUV.x - 1.0, tip = vUV.y;   // dark contacts, translucent biting edge
            albedo = vec3(0.86, 0.83, 0.76) * (0.96 + 0.05 * vnoise(vRest.xy * 30.0)) * mix(0.93, 1.0, smoothstep(0.0, 0.5, tip));   // ivory, a touch warmer at the neck
            albedo = mix(albedo, vec3(0.80, 0.85, 0.92), 0.55 * smoothstep(0.78, 1.0, tip));
            albedo *= mix(0.80, 1.0, shadow);              // separations barely visible, as in a perfect smile
            ao *= mix(0.75, 1.0, shadow);
            coat = 0.9; coatRough = 0.03;
        }
    } else if (m == 2) {               // tongue: pink, fine papillae, median groove, wet
        vec3 R0 = vRest;
        float pap = vnoise3(R0 * 30.0), pap2 = vnoise3(R0 * 75.0);
        float mid = exp(-R0.x * R0.x / 0.02);
        // Muted rose-red with darker papillae and a faint whitish coat on their
        // tips (filiform papillae) -- a flat bright pink reads as candy.
        vec3 base = mix(vec3(0.42, 0.11, 0.12), vec3(0.50, 0.16, 0.17), pap);
        float tipsCoat = smoothstep(0.62, 0.9, pap2) * (1.0 - 0.6 * mid);
        albedo = mix(base, vec3(0.62, 0.42, 0.42), 0.35 * tipsCoat) * (1.0 - 0.18 * mid);
        vec3 bmp = bump3(R0 * 75.0, 0.2);
        Nb = normalize(Ng + 0.012 * bmp + 0.006 * bump3(R0 * 30.0, 0.2));
        Nc = normalize(Ng + 0.003 * bmp);
        rough = 0.55; coat = 0.55; coatRough = 0.06; sss = 0.8; spec = 0.03; ao = max(ao, 0.45);
    } else if (m == 4) {               // inside of the mouth
        // Near the opening this is the wet inner lip (deep red); deeper in, the dark mouth.
        float front = uAsset > 0.5 ? smoothstep(-1.4, -0.3, vPos.z) : 0.0;
        // Inner lip / cheek lining near the opening: moist pink-red mucosa
        // (lit, slightly wet); deeper in it falls into the dark of the mouth.
        // Deeper in it is still cheek lining -- dim, wet, reddish-pink tissue,
        // never a black hole (a black void beside the teeth read as hollow cheeks).
        albedo = mix(vec3(0.30, 0.08, 0.09), vec3(0.50, 0.13, 0.14), front) * (0.92 + 0.12 * fbm3(vRest * 8.0));
        rough = 0.42; coat = mix(0.35, 0.5, front); coatRough = 0.08; sss = 0.7; spec = 0.02;
        ao *= mix(0.55, 0.9, front);
    } else {                           // gums: wet pink
        // Gums: matte coral-pink with the fine stippled texture of attached gingiva.
        float stip = vnoise3(vRest * 55.0) * 0.6 + vnoise3(vRest * 23.0) * 0.4;
        albedo = vec3(0.86, 0.46, 0.48) * (0.9 + 0.18 * stip);           // healthy light coral pink
        Nb = normalize(Ng + vec3(stip - 0.5, stip - 0.5, 0.0) * 0.06);
        if (vUV.x > 0.5) {                                                 // sculpted gums: real zones
            float margin = vUV.x - 1.0, dist = vUV.y;
            float mucosa = smoothstep(0.35, 0.6, dist);
            vec3 attached = vec3(0.74, 0.36, 0.36) * (0.88 + 0.22 * stip);   // coral, stippled (orange-peel)
            vec3 mucosal  = vec3(0.55, 0.14, 0.16) * (0.9 + 0.15 * fbm3(vRest * 18.0));   // redder, smooth, vessels
            albedo = mix(attached, mucosal, mucosa);
            albedo = mix(albedo, vec3(0.58, 0.20, 0.21), 0.6 * margin);       // free margin hugging the tooth
            ao *= mix(0.55, 1.0, smoothstep(0.0, 0.06, dist));                // contact shadow at the tooth
            // Orange-peel stipple of attached gingiva: tiny dimples that show in
            // the wet highlights; the mucosa above is smooth and glossy.
            vec3 pits = bump3(vRest * 140.0, 0.15) + 0.5 * bump3(vRest * 60.0, 0.15);
            Nb = normalize(Ng + (1.0 - mucosa) * 0.018 * pits);
        }
        rough = 0.5; coat = 0.45; coatRough = 0.07; sss = 1.0; spec = 0.02;   // saliva film
        ao = max(ao, 0.45);                                                   // thin tissue: light passes through, never black
        // The tongue side of the arch is not gingiva but the floor of the mouth
        // (and the palate side above): deeper red, wet, and in the mouth's shadow.
        vec2 toIn = normalize(vec2(0.0, -4.5) - vPos.xz);
        float lingual = smoothstep(0.1, 0.6, dot(normalize(Ng.xz + 1e-4), toIn));
        albedo = mix(albedo, vec3(0.50, 0.12, 0.14) * (0.9 + 0.18 * stip), lingual);
        coat = mix(coat, 0.6, lingual);
        ao = mix(ao, ao * 0.45, lingual);
    }
    vec3 Ld[3]; vec3 Lc[3];
    Ld[0] = normalize(vec3(-0.65, 0.8, 0.6));  Lc[0] = vec3(1.0, 0.96, 0.92) * 2.6;    // key: high side softbox
    Ld[1] = normalize(vec3(0.8, 0.15, 0.55));  Lc[1] = vec3(0.85, 0.9, 1.0) * 0.35;    // fill
    Ld[2] = normalize(vec3(0.3, 0.5, -0.8));   Lc[2] = vec3(1.0, 0.55, 0.5) * 1.3;     // rim from behind
    float nv = max(dot(Nb, V), 1e-3);
    vec3 col = vec3(0.0);
    for (int i = 0; i < 3; ++i) {
        vec3 L = Ld[i], H = normalize(L + V);
        vec3 nl3 = vec3(dot(normalize(mix(Nb, Ng, 0.9)), L), dot(normalize(mix(Nb, Ng, 0.6)), L), dot(Nb, L));
        vec3 wrapped = clamp((nl3 + sss * 0.4) / (1.0 + sss * 0.4), 0.0, 1.0);
        float nl = max(dot(Nb, L), 0.0), nh = max(dot(Nb, H), 0.0), vh = max(dot(V, H), 0.0);
        float Fb = F_schlick(spec, vh);
        float s = D_ggx(nh, rough) * V_smith(nv, max(nl, 1e-3), rough) * Fb * nl;
        float ncl = max(dot(Nc, L), 0.0), nch = max(dot(Nc, H), 0.0);
        float Fc = F_schlick(0.04, vh);
        float cs = coat * D_ggx(nch, coatRough) * V_smith(max(dot(Nc, V), 1e-3), max(ncl, 1e-3), coatRough) * Fc * ncl;
        col += Lc[i] * ((albedo * wrapped / PI * 3.0) * (1.0 - coat * Fc) + vec3(s) + vec3(cs));
        col += Lc[i] * albedo * sss * 0.35 * pow(max(dot(V, -L), 0.0), 4.0);      // back-lit glow
    }
    // Image-based light: diffuse fill + specular reflections of the studio.
    col += albedo * envDiffuse(Nb) * 0.35 * (1.0 + sss * 0.3);
    vec3 R = reflect(-V, Nc);
    float Fv = F_schlick(0.04, max(dot(Nc, V), 0.0));
    // Lip gloss: a thick clear film -- strong, sharp reflections of the studio.
    float gloss = (m == 0) ? smoothstep(0.3, 0.7, vUV.x) : 0.0;
    col += envSpec(R, coatRough * 4.0) * coat * mix(min(Fv, 0.25), min(0.06 + Fv, 0.32), gloss);
    vec3 Rb = reflect(-V, Nb);
    col += envSpec(Rb, rough) * F_schlick(spec, nv) * 0.12 * (m == 4 ? 0.0 : 1.0);
    // Wet sparkle: tiny, sharp, sparse highlights on lips and tongue.
    if (m == 0 || m == 2) {
        float sp = step(0.985, vnoise(vPos.xy * 140.0)) * pow(max(dot(Nc, normalize(Ld[0] + V)), 0.0), 120.0);
        col += vec3(2.5) * sp * coat;
    }
    col *= ao;
    // Filmic tone curve (ACES fit), gamma.
    vec3 x = col * 0.9;
    vec3 t = clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
    vec3 outc = pow(t, vec3(1.0 / 2.2));
    oColor = vec4(mix(outc, vec3(0.035, 0.02, 0.028), bg), 1.0);
}
)";

GLuint compile(GLenum type, const char* src) {
    GLuint s = p_glCreateShader(type);
    p_glShaderSource(s, 1, &src, nullptr);
    p_glCompileShader(s);
    GLint ok = 0; p_glGetShaderiv(s, kCOMPILE_STATUS, &ok);
    if (!ok) { char log[1024]; p_glGetShaderInfoLog(s, 1024, nullptr, log); std::fprintf(stderr, "HotStuff shader: %s\n", log); return 0; }
    return s;
}

// ── The anatomy (real scale, cm; x right, y up, z toward the viewer) ───────
//
// Teeth: all 32, real crown sizes (mesio-distal width, crown height, labio-
// lingual depth; mm/10) on an elliptical dental arch. Upper row fixed to the
// skull, lower row rotates with the jaw about the condyle. Tongue: one body
// rooted at the back of the mouth (never disappears). Lips: balanced, ~1 cm
// in front of the incisors, corners wrapping back to the premolars.
struct ToothSpec { float w, h, d; int type; };   // type 0 incisor, 1 canine, 2 premolar, 3 molar
const ToothSpec kUpper[8] = {{0.86f, 1.05f, 0.70f, 0}, {0.66f, 0.90f, 0.62f, 0}, {0.76f, 1.00f, 0.80f, 1}, {0.70f, 0.85f, 0.90f, 2},
                             {0.66f, 0.80f, 0.90f, 2}, {1.00f, 0.75f, 1.10f, 3}, {0.90f, 0.70f, 1.05f, 3}, {0.85f, 0.65f, 1.00f, 3}};
const ToothSpec kLower[8] = {{0.53f, 0.90f, 0.60f, 0}, {0.59f, 0.95f, 0.62f, 0}, {0.69f, 1.08f, 0.75f, 1}, {0.70f, 0.85f, 0.78f, 2},
                             {0.71f, 0.80f, 0.82f, 2}, {1.12f, 0.75f, 1.05f, 3}, {1.05f, 0.70f, 1.00f, 3}, {1.00f, 0.65f, 0.95f, 3}};

struct Arch {
    float A, B, z0;                                  // half-width, depth, z of the front
    V3 at(float t) const { return {A * std::sin(t), 0.f, z0 - B * (1.f - std::cos(t))}; }
    // Parameter t reached after walking arc length s from the midline.
    float tAt(float s) const { float t = 0, acc = 0; while (acc < s && t < 2.2f) { V3 a = at(t), b = at(t + 0.002f); acc += std::sqrt(dot(b - a, b - a)); t += 0.002f; } return t; }
};

V3 jawRot(V3 p, float th) {                           // lower jaw: rotation about the condyle
    const float cy = 2.0f, cz = -8.0f, c = std::cos(th), s = std::sin(th);
    float y = p.y - cy, z = p.z - cz;
    return {p.x, cy + y * c - z * s, cz + y * s + z * c};
}

void buildMouth(Mesh& M, Mesh& Occ, const MouthShape& m, const Pose& p, float& frontZ) {
    const float th = m.jawAngle;
    const float round_ = p[LIP_ROUND], spread = p[LIP_SPREAD];
    const float prot = std::max(p[LIP_PROTRUDE], 0.6f * round_);
    const float gap = std::max(0.f, m.lipGap);
    frontZ = -0.4f;

    // ── Teeth ──────────────────────────────────────────────────────────────
    const Arch upper{2.75f, 4.7f, 0.f}, lower{2.6f, 4.5f, -0.22f};
    auto tooth = [&](const Arch& ar, float sMid, const ToothSpec& t, bool up) {
        float tm = ar.tAt(std::fabs(sMid)) * (sMid < 0 ? -1.f : 1.f);
        V3 c = ar.at(tm), c2 = ar.at(tm + 0.01f);
        V3 tang = norm(c2 - c), out = norm(V3{tang.z, 0.f, -tang.x});    // labial direction
        if (out.z < 0 && std::fabs(c.x) < 0.01f) out = out * -1.f;
        if (dot(out, V3{c.x, 0, c.z - (ar.z0 - ar.B)}) < 0) out = out * -1.f;
        // Curve of Spee: back teeth sit slightly higher (upper) / lower teeth rise to meet them.
        float spee = 0.12f * (sMid / 6.f) * (sMid / 6.f);   // |s|^2
        float edgeY = up ? 0.0f + spee : 0.18f + spee;               // overbite: lower incisors tuck behind
        M.grid(16, 16, TEETH, false, [&](float uu, float vv) {
            float a = (uu * 2 - 1) * 3.14159265f;                   // around the crown
            float yn = vv;                                          // 0 = biting edge, 1 = gum
            auto spow = [](float x, float e) { return (x < 0 ? -1.f : 1.f) * std::pow(std::fabs(x), e); };
            float ex = t.type == 0 ? 0.35f : 0.5f;                  // incisors boxier
            float cx = spow(std::cos(a), ex), cz = spow(std::sin(a), ex);
            // Incisors: shovel -- thin at the edge, full at the neck. Back teeth: blocky.
            float depth = t.type == 0 ? t.d * (0.25f + 0.75f * std::pow(yn, 0.6f)) : t.type == 1 ? t.d * (0.45f + 0.55f * yn) : t.d;
            float width = t.w * (0.92f + 0.08f * std::sin(yn * 3.14159f)) * (t.type == 3 ? 1.f : (0.82f + 0.18f * std::min(1.f, yn * 3.f)));
            float lx = 0.5f * width * cx, lz = 0.5f * depth * cz;
            float edge = 0.f;
            if (t.type == 1) edge = 0.16f * (1.f - std::fabs(cx));               // canine cusp tip
            if (t.type >= 2) edge = 0.06f * std::cos(cx * 3.14159f * (t.type == 3 ? 2.f : 1.f)); // cusps
            float ly = yn * t.h - edge * (1.f - yn);
            V3 local = tang * lx + out * (lz - 0.5f * depth * 0.2f);
            V3 pnt = c + local;
            pnt.y = up ? edgeY + ly : edgeY - ly;
            if (!up) pnt = jawRot(pnt, th);
            return pnt;
        });
    };
    for (int side = -1; side <= 1; side += 2) {
        float su = 0.f, sl = 0.f;
        for (int i = 0; i < 8; ++i) {
            tooth(upper, side * (su + 0.5f * kUpper[i].w), kUpper[i], true);   su += kUpper[i].w + 0.01f;
            tooth(lower, side * (sl + 0.5f * kLower[i].w), kLower[i], false);  sl += kLower[i].w + 0.01f;
        }
    }
    // tAt walks positive arc only: mirror handled by sign of s.
    // Gums: scalloped band along each arch above/below the necks.
    for (int up = 1; up >= 0; --up) {
        const Arch& ar = up ? upper : lower;
        M.grid(120, 6, GUM, false, [&](float uu, float vv) {
            float s = (uu * 2 - 1) * 6.6f;
            float t = ar.tAt(std::fabs(s)) * (s < 0 ? -1.f : 1.f);
            V3 c = ar.at(t);
            V3 c2 = ar.at(t + 0.01f), tang = norm(c2 - c), out = norm(V3{tang.z, 0, -tang.x});
            if (dot(out, V3{c.x, 0, c.z - (ar.z0 - ar.B)}) < 0) out = out * -1.f;
            float papilla = 0.12f * std::pow(std::fabs(std::cos(s * 3.14159f / 0.75f)), 3.f);
            float neck = up ? 0.82f + papilla * (1 - vv) : -0.62f - papilla * (1 - vv);
            V3 pnt = c + out * (0.18f - 0.15f * vv);
            pnt.y = up ? neck + 0.9f * vv : 0.18f + neck - 0.9f * vv;
            return up ? pnt : jawRot(pnt, th);
        });
    }

    // ── Tongue: rooted at the back, fills the floor between the lower molars ─
    {
        const float out = std::clamp(p[TIP_OUT], 0.f, 1.f);
        const float tby = std::clamp(p[TB_Y], -1.5f, 1.5f), tbx = std::clamp(p[TB_X], -1.5f, 1.5f);
        const float tipUp = std::clamp(p[TIP_UP], -1.f, 1.2f), lat = std::clamp(p[TIP_LAT], -1.f, 1.f);
        V3 root = {0, -2.6f, -6.2f};
        V3 dorsum = {0, -0.55f + 0.45f * tby, -2.6f + 0.45f * tbx + 0.6f * out};
        V3 tip = {lat * (0.3f + 1.1f * out),
                  -0.45f + 0.5f * tipUp * (1.f - out) + (0.09f + 0.55f * tipUp) * out,
                  -0.75f + 0.3f * std::clamp(p[TIP_FWD], -1.f, 1.f) + 3.3f * out};
        // Jaw carries the tongue (rest of the tongue ~70%, tip with the jaw).
        root = jawRot(root, 0.5f * th); dorsum = jawRot(dorsum, 0.7f * th);
        if (out < 0.5f) tip = jawRot(tip, th * (1.f - out)); else tip = jawRot(tip, 0.5f * th);
        auto spine = [&](float s) {                    // quadratic Bezier root -> dorsum -> tip
            float a = 1 - s; return root * (a * a) + dorsum * (2 * a * s) + tip * (s * s); };
        M.grid(48, 28, TONGUE, false, [&](float ss, float uu) {
            float s = ss;
            float phi = uu * 6.2831853f;
            V3 c = spine(s);
            V3 fwd = norm(spine(std::min(1.f, s + 0.01f)) - spine(std::max(0.f, s - 0.01f)));
            V3 side = norm(cross(fwd, V3{0, 1, 0})); V3 upv = norm(cross(side, fwd));
            // Width: wide body between the molars, rounded tip (real, not a blade).
            float wBody = 4.4f - 1.2f * out;
            float w = 0.5f * (wBody * std::pow(std::max(0.f, 1.f - std::pow(s, 3.0f)), 0.45f) + 0.0f);
            w = std::max(w, 0.02f);
            float hgt = (0.95f - 0.35f * s) * std::pow(std::max(0.f, 1.f - std::pow(s, 6.f)), 0.3f);
            float cs = std::cos(phi), sn = std::sin(phi);
            float top = sn > 0 ? std::pow(sn, 0.7f) : sn;            // flatter, fuller dorsum
            float groove = sn > 0 ? -0.08f * std::exp(-cs * cs / 0.02f) * (1 - s) : 0.f;   // median sulcus
            return c + side * (w * cs) + upv * (0.5f * hgt * top + groove);
        });
    }

    // ── Mouth interior: dark, wet, behind everything ─────────────────────
    M.grid(48, 16, CAVITY, true, [&](float uu, float vv) {
        float a = uu * 6.2831853f;
        float r = 3.0f - 0.8f * vv;
        V3 pnt = {r * 1.05f * std::cos(a), 0.3f + r * 0.9f * std::sin(a), -0.6f - 5.8f * vv};
        if (std::sin(a) < 0) pnt = jawRot(pnt, th);
        return pnt;
    });

    // ── Lips ─────────────────────────────────────────────────────────────
    const float halfW = 0.5f * std::max(3.0f, m.lipWidthCm * 1.7f);
    const float pinch = 1.7f + 1.4f * round_ - 0.5f * spread;
    auto env = [&](float u) { return std::pow(std::max(0.f, 1.f - std::pow(std::fabs(u), pinch)), 0.55f); };
    const float jawFront = 2.0f + 8.0f * 0.f;  (void)jawFront;
    const float opUp = 0.42f * gap + 0.02f, opDown = 0.58f * gap + 0.02f;
    const float zFront = 0.95f + 0.6f * prot;
    auto zArch = [&](float u) { return zFront - (zFront + 0.85f) * u * u; };
    // Balanced lips: upper ~85% of the lower.
    const float thickL = std::min(1.0f + 0.25f * round_ - 0.25f * spread, halfW * 0.5f);
    const float thickU = 0.85f * thickL;
    const float fullL = 0.55f + 0.25f * round_, fullU = 0.85f * fullL;
    const float yMid = -0.25f;                        // lip line ~2.5 mm below the upper incisal edge... at rest
    auto lipPoint = [&](float uu, float v, bool upperLip) {
        float u = uu * 2.f - 1.f;
        float e = std::pow(std::max(0.f, 1.f - std::pow(std::fabs(u), 2.2f)), 0.55f);
        float bow = upperLip ? 1.f - 0.2f * std::exp(-std::pow(u / 0.11f, 2.f)) + 0.12f * std::exp(-std::pow((std::fabs(u) - 0.28f) / 0.14f, 2.f)) : 1.f;
        float sgn = upperLip ? 1.f : -1.f;
        float edgeY = upperLip ? yMid + opUp * env(u) : yMid - opDown * env(u);
        float x = u * halfW;
        float thick = (upperLip ? thickU : thickL) * e * bow;
        float full = (upperLip ? fullU : fullL) * e;
        if (v < 0.f) {                                // rolls inward, wet
            float t = -v / 0.35f;
            return V3{x * (1.f - 0.05f * t), edgeY - sgn * 0.05f * t * e, zArch(u) - 0.6f * t * e};
        }
        float a = v * 3.14159265f;
        float yy = edgeY + sgn * thick * (0.5f - 0.5f * std::cos(a));
        float zz = zArch(u) + full * std::sin(a) - 0.25f * v * v * e;
        zz += 0.045f * e * std::exp(-std::pow((v - 0.93f) / 0.04f, 2.f));    // lip line ridge
        return V3{x * (1.f + 0.02f * v), yy, zz};
    };
    M.grid(80, 22, LIPS, false, [&](float u, float v) { return lipPoint(u, -0.35f + 1.35f * v, true); });
    M.grid(80, 22, LIPS, true,  [&](float u, float v) { return lipPoint(u, -0.35f + 1.35f * v, false); });

    // Invisible face mask (depth only): the mouth is the only hole, so teeth,
    // gums and tongue are seen only through the lips.
    for (int half = 0; half < 2; ++half) {
        const bool up = half == 0;
        Occ.grid(80, 20, SKIN, !up, [&](float uu, float vv) {
            V3 B = lipPoint(uu, 1.f, up);
            float dx = B.x, dy = B.y - yMid, len = std::sqrt(dx * dx + dy * dy) + 1e-4f;
            float r = vv * vv * 7.f + vv * 0.4f;
            float x = B.x + dx / len * r * 1.1f, y = B.y + dy / len * r;
            float z = B.z - 0.15f * std::sqrt(vv);
            if (vv > 0.05f) z = std::max(z, std::min(B.z, 1.2f - 0.07f * x * x - 0.03f * (y - yMid) * (y - yMid)));
            return V3{x, y, z};
        });
    }
}

} // namespace

namespace hotstuff_ui {

// Loads teeth/gums for drawing from an HSM1 file (fit_cgt_teeth.py output).
// All four parts or nothing, so the mouth is never half swapped.
void Mouth3D::loadDrawTeeth(const std::string& path) {
    m_drawTeeth.clear();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::fprintf(stderr, "[HotStuff] teeth: cannot open %s\n", path.c_str()); return; }
    auto rd = [&](void* p, size_t n) { return std::fread(p, 1, n, f) == n; };
    char magic[4]; int32_t nParts = 0, nAct = 0;
    bool ok = rd(magic, 4) && std::memcmp(magic, "HSM1", 4) == 0 && rd(&nParts, 4) && rd(&nAct, 4) && nAct == 0;
    std::vector<DrawPart> out;
    for (int p = 0; ok && p < nParts; ++p) {
        char nm[33] = {}; int32_t mat = 0, nv = 0, nf = 0, mask = 0;
        ok = rd(nm, 32) && rd(&mat, 4) && rd(&nv, 4) && rd(&nf, 4) && nv > 0 && nf > 0;
        if (!ok) break;
        DrawPart dp; dp.name = nm; dp.material = mat; dp.lower = dp.name.find("bottom") != std::string::npos;
        dp.rest.resize((size_t)nv * 3); dp.tris.resize((size_t)nf * 3);
        std::vector<float> uv((size_t)nv * 2);
        dp.u.resize(nv); dp.v.resize(nv);
        ok = rd(dp.rest.data(), dp.rest.size() * 4) && rd(uv.data(), uv.size() * 4) && rd(dp.u.data(), dp.u.size() * 4)
          && rd(dp.tris.data(), dp.tris.size() * 4) && rd(&mask, 4) && mask == 0;
        for (int i = 0; i < nv; ++i) dp.v[i] = uv[2 * i + 1];     // teeth: u = 1 + contact shadow, v = tip (fit_cgt_teeth.py)
        if (!ok) break;
        dp.nrm.assign(dp.rest.size(), 0.f);
        for (size_t t = 0; t + 2 < dp.tris.size(); t += 3) {
            const int a = dp.tris[t], b = dp.tris[t + 1], c = dp.tris[t + 2];
            if (a < 0 || b < 0 || c < 0 || a >= nv || b >= nv || c >= nv) { ok = false; break; }
            const float* A = &dp.rest[3 * a]; const float* B = &dp.rest[3 * b]; const float* C = &dp.rest[3 * c];
            const float u[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]}, v[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
            const float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            for (int i : {a, b, c}) for (int k = 0; k < 3; ++k) dp.nrm[3 * i + k] += n[k];
        }
        for (size_t i = 0; i + 2 < dp.nrm.size(); i += 3) {
            const float l = std::sqrt(dp.nrm[i] * dp.nrm[i] + dp.nrm[i + 1] * dp.nrm[i + 1] + dp.nrm[i + 2] * dp.nrm[i + 2]);
            if (l > 1e-12f) { dp.nrm[i] /= l; dp.nrm[i + 1] /= l; dp.nrm[i + 2] /= l; } else dp.nrm[i + 2] = 1.f;
        }
        out.push_back(std::move(dp));
    }
    std::fclose(f);
    if (ok && out.size() == 4) m_drawTeeth = std::move(out);
    std::fprintf(stderr, "[HotStuff] teeth %s: %s (%zu parts)\n", path.c_str(), m_drawTeeth.empty() ? "NOT loaded" : "loaded", out.size() + m_drawTeeth.size());
}


Mouth3D::~Mouth3D() {
    // GL objects die with the panel's context; nothing safe to do from another thread.
    m_simRun.store(false);
    if (m_sim.joinable()) m_sim.join();
}

void Mouth3D::simLoop() {
    using clk = std::chrono::steady_clock;
    hotstuff::Pose pose;
#ifdef _OPENMP
    // Leave one core for the audio and UI threads (measured: 8 spinning
    // workers on 4 cores made the serial stages up to 2.5x slower).
    if (!std::getenv("OMP_NUM_THREADS")) omp_set_num_threads(std::max(1, physicalCores() - 1));
#endif
    { std::lock_guard<std::mutex> lk(m_poseMx); pose = m_simPose; }
    // Baked pose space (mouth.hsk next to mouth.hsb): shapes from the accurate
    // offline simulation, blended by the pose in real time -- the mouth follows
    // the sound with no lag. HOTSTUFF_LIVE_PHYSICS=1 runs the live solver.
    bool baked = false;
    if (!std::getenv("HOTSTUFF_LIVE_PHYSICS")) {
        std::string hsk = m_assetPath; const size_t dot = hsk.rfind('.');
        if (dot != std::string::npos) baked = m_asset.loadBake(hsk.substr(0, dot) + ".hsk");
        if (baked && dot != std::string::npos) m_asset.loadCorrections(hsk.substr(0, dot) + ".hsp");
        std::fprintf(stderr, "[HotStuff] 3D mouth: %s\n", baked ? "baked pose space (real time)" : "live physics");
    }
    if (std::getenv("HOTSTUFF_NO_CONTACT")) m_asset.resolveBakedContacts = false;   // dev: compare with the contact passes off
    if (baked) m_asset.applyBaked(pose); else m_asset.settle(pose, 0.3f);
    std::vector<std::vector<float>> pos, nrm;
    auto publish = [&]() {
        const auto& parts = m_asset.parts();
        pos.resize(parts.size()); nrm.resize(parts.size());
        for (size_t i = 0; i < parts.size(); ++i) {
            if (m_asset.hideCoarseTeeth && (parts[i].material == 1 || parts[i].material == 5)) continue;   // never drawn
            pos[i] = parts[i].pos; nrm[i] = parts[i].nrm;
        }
        { std::lock_guard<std::mutex> lk(m_snapMx); m_snapPos.swap(pos); m_snapNrm.swap(nrm); m_snapJaw = m_asset.jawAngle(); }
        m_snapSeq.fetch_add(1);
        m_simReady.store(true);
    };
    publish();
    auto last = clk::now();
    if (baked) {
        // Each control follows the pose through a 20 ms smoothing (fluid, like
        // muscle, never steppy), then the baked shapes are blended.
        hotstuff::Pose shown = pose, applied = pose;
        while (m_simRun.load()) {
            const auto t0 = clk::now();
            const float dt = std::clamp(std::chrono::duration<float>(t0 - last).count(), 1e-4f, 0.1f);
            last = t0;
            { std::lock_guard<std::mutex> lk(m_poseMx); pose = m_simPose; }
            const float k = 1.f - std::exp(-dt / 0.020f);
            float moved = 0.f;
            for (int a = 0; a < hotstuff::ART_COUNT; ++a) { const float s0 = shown[a]; shown[a] += (pose[a] - shown[a]) * k; moved = std::max(moved, std::fabs(shown[a] - applied[a])); (void)s0; }
            // A mouth that is not moving costs nothing: same shape, same picture.
            if (moved > 2e-4f) { m_asset.applyBaked(shown); applied = shown; publish(); }
            m_simMs.store(std::chrono::duration<float, std::milli>(clk::now() - t0).count());
            m_simRate.store(dt);
            const auto next = t0 + std::chrono::microseconds(2857);           // up to 350 updates/s
            if (clk::now() < next) std::this_thread::sleep_until(next);
        }
        return;
    }
    float perSubMs = 0.f;                   // measured cost of one substep (EMA)
    const bool fullSub = std::getenv("HOTSTUFF_FULL_SUBSTEPS") != nullptr;   // dev: accuracy over real time
    while (m_simRun.load()) {
        const auto t0 = clk::now();
        float dt = std::chrono::duration<float>(t0 - last).count();
        last = t0;
        // Tissue time follows wall time: dt is the real time since the last
        // step (up to 1/20 s), and the substep count is capped so one step
        // costs at most ~75% of the time it simulates. A slow CPU gives
        // softer tissue, never slow motion.
        dt = std::clamp(dt, 1.f / 240.f, 1.f / 20.f);
        if (perSubMs > 0.f && !fullSub) m_asset.maxSubsteps = std::max(2, (int)(0.75f * dt * 1000.f / perSubMs));
        { std::lock_guard<std::mutex> lk(m_poseMx); pose = m_simPose; }
        m_asset.step(pose, dt);
        publish();
        const float ms = std::chrono::duration<float, std::milli>(clk::now() - t0).count();
        // Cost of ONE substep, measured on the substeps alone: counting the fixed
        // per-step work (muscles, surfaces, publishing) as substep cost made the
        // budget collapse to 2 substeps and the tissue lag far behind the pose.
        const float per = m_asset.lastSubstepsMs() / std::max(1, m_asset.lastSubsteps());
        perSubMs = perSubMs > 0.f ? perSubMs + 0.2f * (per - perSubMs) : per;
        m_simMs.store(ms);
        // Dev: HOTSTUFF_SIMSTATS=1 prints once a second how the tissue keeps up.
        static const bool stats = std::getenv("HOTSTUFF_SIMSTATS") != nullptr;
        if (stats) {
            static int nSteps = 0, subUsed = 0, subFull = 0; static float msSum = 0.f; static auto t0s = clk::now();
            ++nSteps; msSum += ms; subUsed += m_asset.lastSubsteps(); subFull += (int)std::ceil(dt * 60.f * 15.f);
            if (clk::now() - t0s > std::chrono::seconds(1)) {
                std::fprintf(stderr, "[sim] %d steps/s, %.1f ms/step (muscles %.1f, substeps %.1f, surfaces %.1f), substeps %d of %d needed (%.0f%%)\n", nSteps, msSum / nSteps, m_asset.lastMuscleMs(), m_asset.lastSubstepsMs(), m_asset.lastSurfaceMs(), subUsed, subFull, 100.f * subUsed / std::max(1, subFull));
                nSteps = subUsed = subFull = 0; msSum = 0.f; t0s = clk::now();
            }
        }
        m_simRate.store(dt);
        // Cap at ~120 steps/s: no need to burn a core when the step is cheap.
        const auto next = t0 + std::chrono::microseconds(8333);
        if (clk::now() < next) std::this_thread::sleep_until(next);
    }
}

bool Mouth3D::init() {
    if (m_failed) return false;
    if (!loadGL()) { m_failed = true; return false; }
    if (const char* y = std::getenv("HOTSTUFF_VIEW_YAW")) m_yaw = (float)std::atof(y);     // dev: fixed camera for comparisons
    GLuint vs = compile(kVERTEX_SHADER, kVS), fs = compile(kFRAGMENT_SHADER, kFS);
    if (!vs || !fs) { m_failed = true; return false; }
    m_prog = p_glCreateProgram();
    p_glAttachShader(m_prog, vs); p_glAttachShader(m_prog, fs);
    p_glBindAttribLocation(m_prog, 0, "aPos"); p_glBindAttribLocation(m_prog, 1, "aNrm"); p_glBindAttribLocation(m_prog, 2, "aMat"); p_glBindAttribLocation(m_prog, 3, "aUV"); p_glBindAttribLocation(m_prog, 4, "aRest");
    p_glLinkProgram(m_prog);
    GLint ok = 0; p_glGetProgramiv(m_prog, kLINK_STATUS, &ok);
    if (!ok) { m_failed = true; return false; }
    {   // The depth pre-pass: each pixel is shaded once, for the surface that shows.
        GLuint zs = compile(kFRAGMENT_SHADER, kFSDepth);
        if (!zs) { m_failed = true; return false; }
        m_progZ = p_glCreateProgram();
        p_glAttachShader(m_progZ, vs); p_glAttachShader(m_progZ, zs);
        p_glBindAttribLocation(m_progZ, 0, "aPos"); p_glBindAttribLocation(m_progZ, 1, "aNrm"); p_glBindAttribLocation(m_progZ, 2, "aMat"); p_glBindAttribLocation(m_progZ, 3, "aUV"); p_glBindAttribLocation(m_progZ, 4, "aRest");
        p_glLinkProgram(m_progZ);
        p_glGetProgramiv(m_progZ, kLINK_STATUS, &ok);
        if (!ok) { m_failed = true; return false; }
    }
    {   // Tiling noise volume, on its own texture unit.
        std::vector<unsigned char> n(32 * 32 * 32);
        uint32_t r = 0x1234567u;
        for (auto& v : n) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; v = (unsigned char)(r >> 24); }
        glGenTextures(1, &m_noiseTex);
        p_glActiveTexture(0x84C1);
        glBindTexture(0x806F, m_noiseTex);
        p_glTexImage3D(0x806F, 0, 0x8229, 32, 32, 32, 0, 0x1903, GL_UNSIGNED_BYTE, n.data());
        glTexParameteri(0x806F, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(0x806F, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(0x806F, GL_TEXTURE_WRAP_S, GL_REPEAT); glTexParameteri(0x806F, GL_TEXTURE_WRAP_T, GL_REPEAT); glTexParameteri(0x806F, 0x8072, GL_REPEAT);
        p_glActiveTexture(0x84C0);
    }
    p_glGenVertexArrays(1, &m_vao); p_glGenBuffers(1, &m_vbo); p_glGenBuffers(1, &m_ibo);
    m_ok = true;
    return true;
}

void Mouth3D::ensureTarget(int w, int h) {
    if (w == m_w && h == m_h && m_fbo) return;
    if (m_fbo) { p_glDeleteFramebuffers(1, &m_fbo); p_glDeleteFramebuffers(1, &m_fboMs); p_glDeleteRenderbuffers(1, &m_rbColor); p_glDeleteRenderbuffers(1, &m_rbDepth); glDeleteTextures(1, &m_tex); }
    m_w = w; m_h = h;
    p_glGenRenderbuffers(1, &m_rbColor); p_glBindRenderbuffer(kRENDERBUFFER, m_rbColor);
    const int samples = std::getenv("HOTSTUFF_MSAA") ? std::atoi(std::getenv("HOTSTUFF_MSAA")) : 4;   // dev: frame rate against quality
    p_glRenderbufferStorageMultisample(kRENDERBUFFER, samples, kRGBA8, w, h);
    p_glGenRenderbuffers(1, &m_rbDepth); p_glBindRenderbuffer(kRENDERBUFFER, m_rbDepth);
    p_glRenderbufferStorageMultisample(kRENDERBUFFER, samples, kDEPTH_COMPONENT24, w, h);
    p_glGenFramebuffers(1, &m_fboMs); p_glBindFramebuffer(kFRAMEBUFFER, m_fboMs);
    p_glFramebufferRenderbuffer(kFRAMEBUFFER, kCOLOR_ATTACHMENT0, kRENDERBUFFER, m_rbColor);
    p_glFramebufferRenderbuffer(kFRAMEBUFFER, kDEPTH_ATTACHMENT, kRENDERBUFFER, m_rbDepth);
    glGenTextures(1, &m_tex); glBindTexture(GL_TEXTURE_2D, m_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, kRGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, kCLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, kCLAMP_TO_EDGE);
    p_glGenFramebuffers(1, &m_fbo); p_glBindFramebuffer(kFRAMEBUFFER, m_fbo);
    p_glFramebufferTexture2D(kFRAMEBUFFER, kCOLOR_ATTACHMENT0, GL_TEXTURE_2D, m_tex, 0);
}

unsigned Mouth3D::render(int w, int h, const MouthShape& m, const Pose& pose, float timeSec) {
    if (w < 16 || h < 16) return 0;
    // Dev: HOTSTUFF_FPS=1 prints frame rate, GPU-inclusive frame cost and sim cost every 2 s.
    static const bool fpsLog = std::getenv("HOTSTUFF_FPS") != nullptr;
    using fclk = std::chrono::steady_clock;
    static fclk::time_point fpsT0 = fclk::now(); static int fpsN = 0; static double fpsBuild = 0, fpsDraw = 0;
    const auto tFrame0 = fclk::now(); auto tBuilt = tFrame0;
    if (!m_ok && !init()) return 0;
    GLint prevFbo = 0, prevVao = 0, prevProg = 0, vp[4];
    glGetIntegerv(kFRAMEBUFFER_BINDING, &prevFbo); glGetIntegerv(kVERTEX_ARRAY_BINDING, &prevVao);
    glGetIntegerv(kCURRENT_PROGRAM, &prevProg); glGetIntegerv(GL_VIEWPORT, vp);
    const bool sizeChanged = w != m_w || h != m_h;
    if (sizeChanged) ensureTarget(w, h);
    else if (!m_fbo) ensureTarget(w, h);

    static thread_local Mesh M, Occ;
    if (!m_asset.loaded() || !m_simReady.load()) { M.clear(); Occ.clear(); }
    float frontZ = 0.f;
    {
        // Expression for the 3D view only (the sound keeps the unmodified pose):
        // the upper lip lifted to show the upper teeth and fangs, and a touch of
        // smile at the corners unless the lips are rounding -- the look of the
        // reference photos. HOTSTUFF_EXPRESSION=0 turns it off.
        static const float expr = std::getenv("HOTSTUFF_EXPRESSION") ? (float)std::atof(std::getenv("HOTSTUFF_EXPRESSION")) : 1.f;
        hotstuff::Pose shown = viewExpression(pose, expr);
        // Dev: hold a fixed pose for screenshots, e.g. HOTSTUFF_POSE=jaw=0,lip_spread=1,lip_upper=1
        if (const char* fp = std::getenv("HOTSTUFF_POSE")) {
            shown = hotstuff::Pose{};
            std::string spec(fp); size_t at = 0;
            while (at < spec.size()) {
                size_t end = spec.find(',', at); if (end == std::string::npos) end = spec.size();
                const std::string kv = spec.substr(at, end - at); const size_t eq = kv.find('=');
                if (eq != std::string::npos) { const int a = hotstuff::artFromName(kv.substr(0, eq).c_str()); if (a >= 0) shown[a] = (float)std::atof(kv.c_str() + eq + 1); }
                at = end + 1;
            }
        }
        // The anatomy limits again, after the view's own additions: the blended
        // (baked) shapes only exist for poses a real mouth can make -- a fully
        // protruded tongue with a near-closed jaw extrapolated into a tongue
        // folded over the upper lip.
        shown = hotstuff::applyAnatomy(shown, hotstuff::Body{});
        std::lock_guard<std::mutex> lk(m_poseMx); m_simPose = shown;
    }
    if (!m_assetTried) {
        m_assetTried = true;
        if (!m_assetPath.empty() && m_asset.load(m_assetPath)) {
            // The sculpted teeth are drawn when present (HOTSTUFF_TEETH=gnm draws the
            // physics' own coarse ones instead).
            const char* teeth = std::getenv("HOTSTUFF_TEETH");
            if (!teeth || std::strcmp(teeth, "gnm") != 0) {
                std::string p = m_assetPath; const size_t sl = p.find_last_of("\\/");
                loadDrawTeeth((sl == std::string::npos ? std::string() : p.substr(0, sl + 1)) + "mouth_cgt.hst");
            }
            m_asset.hideCoarseTeeth = !m_drawTeeth.empty();
            m_simRun.store(true); m_sim = std::thread(&Mouth3D::simLoop, this);
        }
    }
    // Until the first settle is published, the procedural mouth is drawn.
    const bool useAsset = m_asset.loaded() && m_simReady.load();
    // Nothing moved since the last picture: it is still right.
    const uint64_t seq = m_snapSeq.load();
    if (useAsset && seq == m_drawnSeq && m_tex && w == m_w && h == m_h && m_yaw == m_drawnView[0] && m_pitch == m_drawnView[1] && m_dist == m_drawnView[2]) return m_tex;
    m_drawnSeq = seq; m_drawnView[0] = m_yaw; m_drawnView[1] = m_pitch; m_drawnView[2] = m_dist;
    std::unique_lock<std::mutex> snapLock(m_snapMx, std::defer_lock);
    if (useAsset) snapLock.lock();          // held only while this frame's mesh is built
    const float lipBox[4] = {-10.f, 10.f, -10.f, 10.f};
    float jawNow = 0.f;
    if (useAsset) {
        // The physical mouth: advance the soft-tissue simulation toward the pose
        // (muscles, bone, contact), then hand the embedded surfaces over.
        // The tissue is stepped on its own thread (simLoop); here we only read
        // its latest published surfaces.
        m_lastT = timeSec;
        frontZ = -0.6f;
        const auto& parts = m_asset.parts();
        static const char* hide = std::getenv("HOTSTUFF_HIDE");      // dev: hide parts by name
        if (M.idx.empty()) {       // first frame: the fixed part of the mesh (colours, rest shape, triangles)
            M.clear(); Occ.clear();
            for (size_t pi = 0; pi < parts.size() && pi < m_snapPos.size(); ++pi) {
                const BodyPart& part = parts[pi];
                if (hide && std::strstr(hide, part.name.c_str())) continue;
                if (!m_drawTeeth.empty() && (part.material == 1 || part.material == 5)) continue;   // drawn from m_drawTeeth
                // With the sculpted gums, the front of the lining (the pocket between
                // lips and teeth) is skipped: stretched by a raised lip it showed as a
                // flat pink band where real gums show.
                const bool skipFrontWall = !m_drawTeeth.empty() && part.material == 4;
                Mesh& dst = part.material == 3 ? Occ : M;
                const uint32_t base = (uint32_t)dst.v.size();
                for (int i = 0; i < part.nf; ++i)
                    dst.v.push_back({0, 0, 0, 0, 0, 1, (float)part.material, part.lipness.empty() ? 0.f : part.lipness[i],
                                     part.edgeDist.empty() ? 0.f : part.edgeDist[i],
                                     part.restF[3 * i], part.restF[3 * i + 1], part.restF[3 * i + 2]});
                for (size_t t = 0; t + 2 < part.tris.size(); t += 3) {
                    // Gums behind the last molars can never be seen through the mouth.
                    if (part.material == 5 && part.restF[3 * part.tris[t] + 2] < -6.0f && part.restF[3 * part.tris[t + 1] + 2] < -6.0f) continue;
                    if (skipFrontWall) {                           // only in the gum band: above/below it the lining is what you see
                        bool front = true;
                        for (int k = 0; k < 3; ++k) { const float* r = &part.restF[3 * part.tris[t + k]]; front = front && r[2] > -1.6f && r[1] < 1.7f && r[1] > -1.7f && std::fabs(r[0]) < 1.5f; }   // front teeth only: beside them is the cheek
                        if (front) continue;
                    }
                    for (int k = 0; k < 3; ++k) dst.idx.push_back(base + (uint32_t)part.tris[t + k]);
                }
            }
            for (int low = 0; low < 2; ++low) {           // the sculpted teeth never change shape: one static buffer per bone
                Mesh T;
                for (const DrawPart& dp : m_drawTeeth) if (dp.lower == (low == 1)) {
                    const uint32_t base = (uint32_t)T.v.size();
                    for (size_t i = 0; 3 * i + 2 < dp.rest.size(); ++i)
                        T.v.push_back({dp.rest[3 * i], dp.rest[3 * i + 1], dp.rest[3 * i + 2], dp.nrm[3 * i], dp.nrm[3 * i + 1], dp.nrm[3 * i + 2], (float)dp.material, dp.u[i], dp.v[i], dp.rest[3 * i], dp.rest[3 * i + 1], dp.rest[3 * i + 2]});
                    for (size_t t = 0; t + 2 < dp.tris.size(); t += 3) {
                        if (dp.material == 5 && dp.rest[3 * dp.tris[t] + 2] < -6.0f && dp.rest[3 * dp.tris[t + 1] + 2] < -6.0f) continue;
                        for (int k = 0; k < 3; ++k) T.idx.push_back(base + (uint32_t)dp.tris[t + k]);
                    }
                }
                p_glGenBuffers(1, &m_vboT[low]); p_glGenBuffers(1, &m_iboT[low]);
                p_glBindBuffer(kARRAY_BUFFER, m_vboT[low]);
                p_glBufferData(kARRAY_BUFFER, (GLsizeiptr)(T.v.size() * sizeof(Vtx)), T.v.data(), 0x88E4);
                p_glBindBuffer(kELEMENT_ARRAY_BUFFER, m_iboT[low]);
                p_glBufferData(kELEMENT_ARRAY_BUFFER, (GLsizeiptr)(T.idx.size() * 4), T.idx.data(), 0x88E4);
                m_nT[low] = (int)T.idx.size();
            }
            m_idxDirty = true;
        }
        size_t atM = 0, atO = 0;
        for (size_t pi = 0; pi < parts.size() && pi < m_snapPos.size(); ++pi) {
            const BodyPart& part = parts[pi];
            if (hide && std::strstr(hide, part.name.c_str())) continue;
            if (!m_drawTeeth.empty() && (part.material == 1 || part.material == 5)) continue;
            Vtx* d = part.material == 3 ? &Occ.v[atO] : &M.v[atM];
            (part.material == 3 ? atO : atM) += part.nf;
            const float* P = m_snapPos[pi].data(); const float* Nn = m_snapNrm[pi].data();
            for (int i = 0; i < part.nf; ++i, P += 3, Nn += 3) { d[i].px = P[0]; d[i].py = P[1]; d[i].pz = P[2]; d[i].nx = Nn[0]; d[i].ny = Nn[1]; d[i].nz = Nn[2]; }
        }
        jawNow = m_snapJaw;
        snapLock.unlock();
    } else {
        // The procedural mouth is only a fallback when the physical one cannot
        // load. While it is still settling (a few seconds at start-up), draw
        // nothing rather than flash a different, cruder mouth.
        if (!m_asset.loaded()) buildMouth(M, Occ, m, pose, frontZ);
    }

    tBuilt = fclk::now();
    {
        static fclk::time_point t0 = fclk::now(); static int n = 0; ++n;
        const double e = std::chrono::duration<double>(fclk::now() - t0).count();
        if (e > 0.5) { m_drawFps.store((float)(n / e)); n = 0; t0 = fclk::now(); }
    }
    p_glBindFramebuffer(kFRAMEBUFFER, m_fboMs);
    glViewport(0, 0, w, h);
    // Inside the mouth, anything with no surface behind it (beside the back
    // teeth, past the cheek lining) is deep shadowed mouth -- dark wet red --
    // not a hole. The face around the lips is painted the background black.
    if (useAsset) glClearColor(0.075f, 0.018f, 0.022f, 1.f); else glClearColor(0.035f, 0.02f, 0.028f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDisable(GL_CULL_FACE); glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);

    p_glUseProgram(m_prog);
    V3 target = {0, -0.3f, -0.6f};
    V3 eye = target + V3{m_dist * std::sin(m_yaw) * std::cos(m_pitch), m_dist * std::sin(m_pitch), m_dist * std::cos(m_yaw) * std::cos(m_pitch)};
    M4 mvp = mul(perspective(0.52f, (float)w / h, 0.5f, 60.f), lookAt(eye, target, {0, 1, 0}));
    p_glUniformMatrix4fv(p_glGetUniformLocation(m_prog, "uMVP"), 1, GL_FALSE, mvp.m);
    p_glUniform3f(p_glGetUniformLocation(m_prog, "uEye"), eye.x, eye.y, eye.z);
    p_glUniform1f(p_glGetUniformLocation(m_prog, "uFront"), frontZ);
    p_glUniform1f(p_glGetUniformLocation(m_prog, "uAsset"), useAsset ? 1.f : 0.f);
    p_glUniform4f(p_glGetUniformLocation(m_prog, "uLipBox"), lipBox[0], lipBox[1], lipBox[2], lipBox[3]);
    (void)timeSec;

    p_glBindVertexArray(m_vao);
    if (!m_vboOcc) { p_glGenBuffers(1, &m_vboOcc); p_glGenBuffers(1, &m_iboOcc); m_idxDirty = true; }
    auto upload = [&](const Mesh& mesh, GLuint vbo, GLuint ibo) {
        p_glBindBuffer(kARRAY_BUFFER, vbo);
        p_glBufferData(kARRAY_BUFFER, (GLsizeiptr)(mesh.v.size() * sizeof(Vtx)), mesh.v.data(), kDYNAMIC_DRAW);
        if (m_idxDirty || !useAsset) { p_glBindBuffer(kELEMENT_ARRAY_BUFFER, ibo); p_glBufferData(kELEMENT_ARRAY_BUFFER, (GLsizeiptr)(mesh.idx.size() * 4), mesh.idx.data(), kDYNAMIC_DRAW); }
    };
    upload(M, m_vbo, m_ibo); upload(Occ, m_vboOcc, m_iboOcc);
    m_idxDirty = false;
    auto bindDraw = [&](GLuint vbo, GLuint ibo, int nIdx) {
        p_glBindBuffer(kARRAY_BUFFER, vbo);
        p_glBindBuffer(kELEMENT_ARRAY_BUFFER, ibo);
        p_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void*)0);
        p_glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void*)12);
        p_glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void*)24);
        p_glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void*)28);
        p_glVertexAttribPointer(4, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void*)36);
        p_glEnableVertexAttribArray(0); p_glEnableVertexAttribArray(1); p_glEnableVertexAttribArray(2); p_glEnableVertexAttribArray(3); p_glEnableVertexAttribArray(4);
        glDrawElements(GL_TRIANGLES, (GLsizei)nIdx, GL_UNSIGNED_INT, nullptr);
    };
    const float* Hg = m_asset.hinge();
    auto drawAll = [&](GLuint prog) {             // the soft surfaces + the teeth on their bones
        const GLint uJ = p_glGetUniformLocation(prog, "uJaw");
        p_glUniform4f(uJ, 1.f, 0.f, 0.f, 0.f);
        bindDraw(m_vbo, m_ibo, (int)M.idx.size());
        // The sculpted teeth are closed solids: their far sides are never seen.
        glEnable(GL_CULL_FACE); glCullFace(GL_BACK);
        if (useAsset && m_nT[0]) bindDraw(m_vboT[0], m_iboT[0], m_nT[0]);
        if (useAsset && m_nT[1]) { p_glUniform4f(uJ, std::cos(jawNow), std::sin(jawNow), Hg[1], Hg[2]); bindDraw(m_vboT[1], m_iboT[1], m_nT[1]); p_glUniform4f(uJ, 1.f, 0.f, 0.f, 0.f); }
        glDisable(GL_CULL_FACE);
    };
    // Depth first with an empty shader (the face mask hides the inside beside
    // the lips), then colour: the costly shader runs only on what shows.
    p_glUseProgram(m_progZ);
    p_glUniformMatrix4fv(p_glGetUniformLocation(m_progZ, "uMVP"), 1, GL_FALSE, mvp.m);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    p_glUniform4f(p_glGetUniformLocation(m_progZ, "uJaw"), 1.f, 0.f, 0.f, 0.f);
    bindDraw(m_vboOcc, m_iboOcc, (int)Occ.idx.size());
    static const bool noPrepassTeeth = std::getenv("HOTSTUFF_NOZ_TEETH") != nullptr;
    if (noPrepassTeeth) { p_glUniform4f(p_glGetUniformLocation(m_progZ, "uJaw"), 1.f, 0.f, 0.f, 0.f); bindDraw(m_vbo, m_ibo, (int)M.idx.size()); } else
    drawAll(m_progZ);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    p_glUseProgram(m_prog);
    p_glUniform1i(p_glGetUniformLocation(m_prog, "uNoise"), 1);
    p_glActiveTexture(0x84C1); glBindTexture(0x806F, m_noiseTex); p_glActiveTexture(0x84C0);
    glDepthMask(GL_FALSE);
    drawAll(m_prog);
    if (useAsset) bindDraw(m_vboOcc, m_iboOcc, (int)Occ.idx.size());          // the face around the lips, in the background colour
    glDepthMask(GL_TRUE);

    // Resolve MSAA into the texture ImGui shows.
    p_glBindFramebuffer(kREAD_FRAMEBUFFER, m_fboMs);
    p_glBindFramebuffer(kDRAW_FRAMEBUFFER, m_fbo);
    p_glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);

    if (fpsLog) {
        if (std::getenv("HOTSTUFF_FPS")[0] != '2') glFinish();   // 2: no wait for the GPU, the true frame rate
        const auto t = fclk::now();
        fpsBuild += std::chrono::duration<double, std::milli>(tBuilt - tFrame0).count();
        fpsDraw += std::chrono::duration<double, std::milli>(t - tBuilt).count();
        ++fpsN;
        const double el = std::chrono::duration<double>(t - fpsT0).count();
        if (el > 2.0) {
            std::fprintf(stderr, "[HotStuff] %.0f fps | mesh build %.2f ms, draw+GPU %.2f ms | sim %.2f ms | %dx%d, %zu verts %zu tris\n", fpsN / el, fpsBuild / fpsN, fpsDraw / fpsN, m_simMs.load(), w, h, M.v.size(), M.idx.size() / 3);
            fpsT0 = t; fpsN = 0; fpsBuild = fpsDraw = 0;
        }
    }
    p_glBindFramebuffer(kFRAMEBUFFER, (GLuint)prevFbo);
    p_glBindVertexArray((GLuint)prevVao);
    p_glUseProgram((GLuint)prevProg);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glDisable(GL_DEPTH_TEST);
    return m_tex;
}

} // namespace hotstuff_ui
