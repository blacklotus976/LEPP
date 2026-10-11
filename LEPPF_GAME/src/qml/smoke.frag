#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    float inhaleIntensity;
    vec2 tipPos;
};

float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = fract(sin(dot(i, vec2(12.7, 31.2))) * 43758.5453);
    float b = fract(sin(dot(i + vec2(1.0, 0.0), vec2(12.7, 31.2))) * 43758.5453);
    return mix(a, b, f.x);
}

float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 3; i++) {
        v += a * noise(p);
        p *= 2.0;
        a *= 0.5;
    }
    return v;
}

void main() {
    vec2 uv = qt_TexCoord0;
    if (uv.y > tipPos.y) discard;

    float exhaleMode = smoothstep(0.2, 1.0, inhaleIntensity);

    // Domain Warping: This makes the smoke "roll" and "circle"
    // We use noise to offset the coordinates of the main smoke
    vec2 warpDir = vec2(fbm(uv * 3.0 + time * 0.2), fbm(uv * 4.0 - time * 0.3));
    vec2 warpedUV = uv + warpDir * (0.05 + exhaleMode * 0.15);

    // Upward flow - faster during exhale
    float vSpeed = time * (0.3 + exhaleMode * 0.4);

    // Create distinct streams by using different noise scales
    float stream1 = fbm(vec2(warpedUV.x * 12.0, warpedUV.y * 2.0 + vSpeed));
    float stream2 = fbm(vec2(warpedUV.x * 25.0 + 5.0, warpedUV.y * 4.0 + vSpeed * 1.5));

    // Mix streams for that "splitting" look
    float n = mix(stream1, stream1 * stream2 * 3.0, exhaleMode * 0.7);

    // Shaping the column
    float width = 0.04 + (exhaleMode * 0.12);
    // Smoke drifts slightly based on warp
    float centerX = 0.5 + (warpDir.x - 0.5) * exhaleMode * 0.1;
    float column = smoothstep(width, 0.0, abs(uv.x - centerX) / (tipPos.y - uv.y + 0.2));

    // Evaporation: Exhale smoke lingers longer
    float fade = smoothstep(tipPos.y, tipPos.y - (0.4 + exhaleMode * 0.4), uv.y);

    float smokeAlpha = n * column * fade * inhaleIntensity;

    // Color: Cool blue idle vs warmer white exhale
    vec3 col = mix(vec3(0.7, 0.75, 0.8), vec3(0.98, 0.98, 1.0), exhaleMode);

    fragColor = vec4(col * smokeAlpha, smokeAlpha * (0.4 + exhaleMode * 0.4));
}