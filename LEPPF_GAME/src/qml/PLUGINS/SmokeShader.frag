#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    vec4 themeColor;
    float bgHeight;
    float bgResolution;
};

float hash(vec2 p) {
    return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453);
}

float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x),
               mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x), f.y);
}

void main() {
    float res = max(0.1, bgResolution);
    vec2 grid = vec2(70.0 * res, 35.0 * res);
    vec2 uv = floor(qt_TexCoord0 * grid) / grid;
    vec2 cell = fract(qt_TexCoord0 * grid);

    // 1. NON-LINEAR HEIGHT
    float h = clamp(bgHeight, 0.0, 1.0);
    // localY: 0 at bottom, 1 at top
    float localY = (1.0 - qt_TexCoord0.y) / max(0.01, h);
    if (qt_TexCoord0.y < (1.0 - h)) discard;

    // 2. THE "SMOKE BRAKE" (Fixes the Wave effect)
    // Instead of time * 1.2 (constant), we make speed decrease with height.
    // We use pow(localY, 0.5) to "stretch" the noise at the top.
    float slowTime = time * 0.5;
    float ascent = (uv.y * 1.5) + (slowTime / (localY + 0.5));

    // 3. SWIRLING COORDINATES
    float drift = sin(time * 0.3 + uv.y * 2.0) * 0.2;
    vec2 smokeUV = vec2(uv.x * 2.5 + drift, ascent);

    // 4. FRACTIONAL DENSITY (Evaporation)
    float n = noise(smokeUV);
    // We "erode" the noise based on height.
    // Higher up = lower intensity AND bigger holes.
    float density = n - (localY * 0.7);

    // Kill the "Plasma/Sea" look by using a sharp cutoff
    if (density < 0.1) discard;

    // 5. ROUNDED RETRO PARTICLES
    float dist = length(cell - 0.5);
    // Particles get smaller AND more transparent as they rise
    float radius = 0.45 * (1.0 - pow(localY, 2.0));
    float shape = step(dist, radius);

    if (shape < 0.1) discard;

    // 6. COLOR & FINAL FADE
    // Desaturated "Retro" Smoke mix
    vec4 smokeCol = mix(vec4(0.4, 0.4, 0.4, 1.0), themeColor, 0.3);
    // Use localY to fade the alpha to 0 at the top calibration point (Feb 2nd limit)
    fragColor = smokeCol * density * (1.0 - localY) * qt_Opacity;
}