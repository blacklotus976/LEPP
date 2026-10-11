#version 440

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix; float qt_Opacity;
    float f1, f2, f3, f4, f5, f6, f7, f8;
    float p1, p2, p3, p4, p5, p6, p7, p8;
    int noteCount; float time; vec2 mousePos;
} ubuf;

layout(location = 0) out vec4 fragColor;
layout(location = 0) in vec2 qt_TexCoord0;

float hash(vec3 p) {
    p = fract(p * vec3(443.897, 441.423, 437.195));
    p += dot(p, p.yzx + 19.19);
    return fract((p.x + p.y) * p.z);
}

void main() {
    vec2 uv = (qt_TexCoord0 - 0.5) * 2.0;
    vec3 ro = vec3(0.0, 0.0, -5.0);
    vec3 rd = normalize(vec3(uv, 1.4));

    float yaw = ubuf.mousePos.x * 3.14;
    float pitch = ubuf.mousePos.y * 3.14;
    mat3 rot = mat3(cos(yaw), 0, sin(yaw), 0, 1, 0, -sin(yaw), 0, cos(yaw)) * mat3(1, 0, 0, 0, cos(pitch), -sin(pitch), 0, sin(pitch), cos(pitch));

    vec3 acc = vec3(0.0);
    float t = 0.5;
    vec3 center = vec3(0.0);

    // Field activation logic
    float isRepelling = clamp(ubuf.p1 + ubuf.p2 + ubuf.p3 + ubuf.p4 + ubuf.p5 + ubuf.p6 + ubuf.p7 + ubuf.p8, 0.0, 1.0);
    float forceStrength = (ubuf.f1 + ubuf.f2 + ubuf.f3 + ubuf.f4 + ubuf.f5 + ubuf.f6 + ubuf.f7 + ubuf.f8) / 8.0;

    for(int i = 0; i < 90; i++) {
        vec3 p = (ro + rd * t) * rot;

        if(max(max(abs(p.x), abs(p.y)), abs(p.z)) < 1.4) {
            vec3 dir = p - center;
            float d = length(dir);

            // 1. REPULSION: Only happens if a note is pressed
            // We use a non-linear push to ensure they "sprint" away
            float pushAmount = isRepelling * (forceStrength * 0.2) * (1.5 / (d + 0.5));

            // 2. PERSISTENCE/DRIFT:
            // We store a displacement that relies on the 'history' of the note press
            // Since we are stateless, we use a time-offset that only grows when isRepelling > 0
            float persistentDisplacement = (isRepelling * ubuf.time * 0.1) + (hash(p) * 0.5);

            // Combine to move coordinates
            vec3 p_phys = p - (normalize(dir) * pushAmount);

            // Add a small drift to the sampled position so they don't look like a grid
            p_phys += driftNoise(p_phys, ubuf.time * 0.2) * (isRepelling * 0.5 + 0.1);

            // SQUEEZE BOUNDARY: Prevents them from forming planes by limiting to a sphere
            float fieldLimit = 1.25;
            if(length(p_phys - center) > fieldLimit) {
                p_phys = center + normalize(p_phys - center) * fieldLimit;
            }

            if (hash(floor(p_phys * 280.0)) > 0.997) {
                // Particles are dimmer when calm, glowing cyan when being pushed [cite: 2026-02-13]
                vec3 col = mix(vec3(0.7, 0.8, 0.9), vec3(0.0, 1.0, 1.0), isRepelling);
                acc += (col * 0.4) / t;
            }
        }
        t += 0.06;
    }

    fragColor = vec4(acc * 4.0, 1.0) * ubuf.qt_Opacity;
}

// Simple drift function to keep them floating
vec3 driftNoise(vec3 p, float t) {
    return vec3(sin(t + p.z), cos(t + p.x), sin(t + p.y)) * 0.05;
}