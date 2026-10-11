#version 310 es
precision highp float;

layout(std140, binding = 0) uniform ubuf {
    mat4 qt_Matrix;
    float qt_Opacity;
    // Alphabetical Order per your Python/JSON setup:
    float beta;  // 2.66
    float dt;    // 0.002
    float n;     // Animation 0 -> 6.28
    float rho;   // 28.0
    float sigma; // 10.0
};

layout(binding = 1) uniform sampler2D source;
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

void main() {
    // 1. PROCEDURAL BACKGROUND
    // We create a deep blue background so black piano keys stand out.
    float gradient = length(qt_TexCoord0 - 0.5);
    vec3 backgroundSpace = mix(vec3(0.05, 0.1, 0.25), vec3(0.01, 0.02, 0.05), gradient);

    // 2. CAMERA & SCENE SETUP
    vec2 uv = (qt_TexCoord0 - 0.5) * 2.0;
    float time = n;

    // Position camera back (100) and at the "Butterfly" eye-level (25)
    float radius = 100.0;
    vec3 ro = vec3(radius * sin(time), 25.0, radius * cos(time));
    vec3 target = vec3(0.0, 0.0, 25.0);

    vec3 fwd = normalize(target - ro);
    vec3 right = normalize(cross(fwd, vec3(0.0, 1.0, 0.0)));
    vec3 up = normalize(cross(right, fwd));
    vec3 rd = normalize(uv.x * right + uv.y * up + 2.0 * fwd);

    // 3. VOLUME SAMPLING
    vec4 butterflyMatter = vec4(0.0);
    float t = 60.0;

    // We step through the volume to find the attractor's wings
    for(int i = 0; i < 50; i++) {
        vec3 p = ro + rd * t;

        // Lorenz Physics (The Trajectories)
        float dx = sigma * (p.y - p.x);
        float dy = p.x * (rho - p.z) - p.y;
        float dz = p.x * p.y - beta * p.z;

        // Calculate the "Butterfly Density" at this point in space
        float speed = length(vec3(dx, dy, dz));
        float mask = smoothstep(1100.0, 300.0, speed) * smoothstep(0.0, 100.0, speed);

        if (mask > 0.1) {
            // 4. PIXEL FLOW
            // Use 'dt' to pull the piano pixels along the attractor path
            vec2 flow = vec2(dx, dy) * dt;
            vec4 pianoPixel = texture(source, fract(qt_TexCoord0 + flow));

            // We accumulate the piano pixels without adding "glow"
            // The shading only darkens the pixel slightly for depth
            float shading = clamp(1.0 - (t / 140.0), 0.2, 1.0);
            butterflyMatter += pianoPixel * mask * shading * 0.15;

            if (butterflyMatter.a > 0.98) break;
        }
        t += 1.2;
    }

    // 5. FINAL COMPOSITION
    // We place the butterfly matter OVER the blue background space.
    // If the piano pixel is black, it will now be a visible "black shape"
    // against the dark blue background.
    vec3 finalRGB = mix(backgroundSpace, butterflyMatter.rgb, clamp(butterflyMatter.a, 0.0, 1.0));

    fragColor = vec4(finalRGB, 1.0) * qt_Opacity;
}