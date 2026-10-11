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

// IMPROVED: Smooth Noise to stop the "grid patterns"
float hash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float smoothNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash(i);
    float b = hash(i + vec2(1.0, 0.0));
    float c = hash(i + vec2(0.0, 1.0));
    float d = hash(i + vec2(1.0, 1.0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

void main() {
    // 1. JITTERED GRID (Breaks the black line patterns)
    float res = max(0.1, bgResolution);
    vec2 grid = vec2(60.0 * res, 30.0 * res);

    // Use noise to slightly offset the UVs (The "Jitter")
    float jitter = smoothNoise(qt_TexCoord0 * 10.0 + time) * 0.02;
    vec2 shiftedUV = qt_TexCoord0 + jitter;

    vec2 uv = floor(shiftedUV * grid) / grid;
    vec2 cell = fract(shiftedUV * grid);

    // 2. HEIGHT CUTOFF (Feb 2nd Calibration)
    float h = clamp(bgHeight, 0.0, 1.0);
    float cutoff = 1.0 - h;
    if (qt_TexCoord0.y < cutoff) discard;

    // 3. LAYERED PHYSICS (The "Tails")
    float speed = time * 1.2;
    // Layer two noise scales for a more "lickering flame" look
    float n1 = smoothNoise(vec2(uv.x * 2.0, uv.y * 1.5 - speed));
    float n2 = smoothNoise(vec2(uv.x * 4.0, uv.y * 2.0 - speed * 1.5));
    float n = (n1 * 0.7 + n2 * 0.3);

    // localY: 0.0 at piano (bottom), 1.0 at peak (top)
    float localY = (1.0 - qt_TexCoord0.y) / max(0.01, h);

    // INTENSITY: Now uses smooth noise for organic transitions
    float intensity = n * (1.1 - localY) * 3.5;

    // 4. TAIL LOGIC (ASCII Shapes)
    float shape = 0.0;
    if (intensity > 1.3) {
        // Base: Heavy Blocks
        shape = step(0.1, cell.x) * step(cell.x, 0.9) * step(0.1, cell.y) * step(cell.y, 0.9);
    } else if (intensity > 0.7) {
        // Middle: Flickering Tails (Crosses)
        shape = step(0.35, cell.x) * step(cell.x, 0.65) + step(0.35, cell.y) * step(cell.y, 0.65);
    } else if (intensity > 0.3) {
        // Tips: Spark Dots
        shape = step(length(cell - 0.5), 0.2);
    }

    if (shape < 0.1) discard;

    // Fading color: Brighter at base, darker at tails
    fragColor = themeColor * (1.1 - localY) * qt_Opacity;
}