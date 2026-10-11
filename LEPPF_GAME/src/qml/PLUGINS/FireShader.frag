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

void main() {
    // 1. GRID & JITTER (Kills the "Scotch Skirt" patterns)
    float res = max(0.1, bgResolution);
    vec2 grid = vec2(80.0 * res, 40.0 * res);
    float jitter = (hash(qt_TexCoord0 + time * 0.01) - 0.5) * (0.007 / res);
    vec2 uv = floor((qt_TexCoord0 + jitter) * grid) / grid;
    vec2 cell = fract((qt_TexCoord0 + jitter) * grid);

    // 2. HEIGHT CALIBRATION (Feb 2nd Request)
    float h = clamp(bgHeight, 0.0, 1.0);
    float cutoff = 1.0 - h;
    if (qt_TexCoord0.y < cutoff) discard;

    // 3. FLAME DYNAMICS (Evaporation Logic)
    float speed = time * 2.5;

    // Bottom Layer: Solid base heat
    float baseNoise = hash(vec2(uv.x, uv.y + speed * 0.5));

    // Top Layer: Faster, turbulent noise used to "carve" holes
    float carveNoise = hash(vec2(uv.x, uv.y + speed * 1.2));

    // localY: 0.0 at bottom, 1.0 at top
    float localY = (1.0 - qt_TexCoord0.y) / max(0.01, h);

    // THE TRICK: As localY increases (going up), the carveNoise gets stronger.
    // This forces the flame to break into chunks at the top.
    float intensity = baseNoise * 2.5;
    intensity -= (carveNoise * localY * 1.5); // Carve holes the higher we go
    intensity *= (1.1 - localY);              // Fade overall strength

    // 4. SHAPE LOGIC
    float shape = 0.0;
    if (intensity > 1.2) {
        shape = step(0.1, cell.x) * step(cell.x, 0.9) * step(0.1, cell.y) * step(cell.y, 0.9);
    } else if (intensity > 0.6) {
        // Vertical "Tails"
        shape = step(0.4, cell.x) * step(cell.x, 0.6) * step(0.1, cell.y) * step(cell.y, 0.9);
    } else if (intensity > 0.2) {
        // Evaporating Sparks
        shape = step(length(cell - 0.5), 0.15);
    }

    if (shape < 0.1) discard;

    // Color: Glow brighter at the bottom, dim at the tips
    fragColor = themeColor * intensity * qt_Opacity;
}