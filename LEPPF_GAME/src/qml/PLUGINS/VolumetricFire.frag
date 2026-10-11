#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    vec3 fireColor;
    float limitY; // Now used as a soft fade-out at the top
    float seed;
    float magnitude;
    float lacunarity;
    float gain;
};

layout(binding = 1) uniform sampler2D fireTex;

// --- NOISE MATH ---
vec3 mod289(vec3 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
vec4 mod289(vec4 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
vec4 permute(vec4 x) { return mod289(((x*34.0)+1.0)*x); }
vec4 taylorInvSqrt(vec4 r) { return 1.79284291400159 - 0.85373472095314 * r; }

float snoise(vec3 v) {
    const vec2 C = vec2(1.0/6.0, 1.0/3.0);
    const vec4 D = vec4(0.0, 0.5, 1.0, 2.0);
    vec3 i  = floor(v + dot(v, C.yyy));
    vec3 x0 = v - i + dot(i, C.xxx);
    vec3 g = step(x0.yzx, x0.xyz);
    vec3 l = 1.0 - g;
    vec3 i1 = min(g.xyz, l.zxy);
    vec3 i2 = max(g.xyz, l.zxy);
    vec3 x1 = x0 - i1 + C.xxx;
    vec3 x2 = x0 - i2 + C.yyy;
    vec3 x3 = x0 - D.yyy;
    i = mod289(i);
    vec4 p = permute(permute(permute(i.z + vec4(0.0, i1.z, i2.z, 1.0)) + i.y + vec4(0.0, i1.y, i2.y, 1.0)) + i.x + vec4(0.0, i1.x, i2.x, 1.0));
    vec4 j = p - 49.0 * floor(p * (1.0/49.0));
    vec4 x_ = floor(j * (1.0/7.0));
    vec4 y_ = floor(j - 7.0 * x_);
    vec4 x = x_ * (1.0/7.0) + 0.5/7.0;
    vec4 y = y_ * (1.0/7.0) + 0.5/7.0;
    vec4 h = 1.0 - abs(x) - abs(y);
    vec4 b0 = vec4(x.xy, y.xy);
    vec4 b1 = vec4(x.zw, y.zw);
    vec4 s0 = floor(b0)*2.0 + 1.0;
    vec4 s1 = floor(b1)*2.0 + 1.0;
    vec4 sh = -step(h, vec4(0.0));
    vec4 a0 = b0.xzyw + s0.xzyw*sh.xxyy;
    vec4 a1 = b1.xzyw + s1.xzyw*sh.zzww;
    vec3 p0 = vec3(a0.xy, h.x); vec3 p1 = vec3(a0.zw, h.y); vec3 p2 = vec3(a1.xy, h.z); vec3 p3 = vec3(a1.zw, h.w);
    vec4 norm = taylorInvSqrt(vec4(dot(p0,p0), dot(p1,p1), dot(p2, p2), dot(p3,p3)));
    p0 *= norm.x; p1 *= norm.y; p2 *= norm.z; p3 *= norm.w;
    vec4 m = max(0.6 - vec4(dot(x0,x0), dot(x1,x1), dot(x2,x2), dot(x3,x3)), 0.0);
    return 42.0 * dot(m*m*m*m, vec4(dot(p0,x0), dot(p1,x1), dot(p2,x2), dot(p3,x3)));
}

float turbulence(vec3 p) {
    float sum = 0.0;
    float freq = 1.0;
    float amp = 1.0;
    for(int i = 0; i < 3; i++) {
        sum += abs(snoise(p * freq)) * amp;
        freq *= lacunarity;
        amp *= gain;
    }
    return sum;
}

vec4 samplerFire (vec3 p) {
    // FIX: Instead of fract(), we use simple clamping or mirroring.
    // p.x is passed as uv.x (0.0 to 1.0).
    // We map it to the texture coordinates directly.
    vec2 st = vec2(p.x, p.y);

    if(st.y <= 0.0 || st.y >= 1.0) return vec4(0.0);

    vec3 noiseP = p;
    // We scale the noise differently than the texture to prevent the "stretched" look
    noiseP.x *= 2.0;
    noiseP.y -= (seed + time) * 0.3;

    st.y += sqrt(st.y) * magnitude * turbulence(noiseP);

    if(st.y <= 0.0 || st.y >= 1.0) return vec4(0.0);

    // We use 'texture' with default wrapping (repeat) set in QML
    vec4 tex = texture(fireTex, st);

    float brightness = tex.r;
    return vec4(fireColor * brightness, brightness);
}

void main() {
    vec2 uv = qt_TexCoord0;
    float invY = 1.0 - uv.y;

    // lp.x spans 0 to 1 across the keys.
    // We adjust lp.z to give the raymarching depth.
    vec3 lp = vec3(uv.x, invY, 0.0);
    lp.y += 0.1;

    vec4 col = vec4(0.0);
    for(int i = 0; i < 12; i++) { // Increased slightly for more density
        lp.z += 0.04;
        col += samplerFire(lp);
    }

    float alphaMask = smoothstep(limitY + 0.1, limitY - 0.1, invY);

    fragColor = vec4(col.rgb, col.a) * alphaMask * qt_Opacity;
}