#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float time;
    float intensity;
    float burnProgress;
    float cigWidth;
    vec4 colorCork;   // Filter color
    vec4 colorBrand;  // Brand ring color
    vec4 colorBody;   // Main paper color
} ubuf;

float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }

void main() {
    vec2 uv = qt_TexCoord0;
    vec2 p = uv - vec2(0.5, 0.5);

    // Discard pixels outside width or already burned
    if (abs(p.x) > ubuf.cigWidth || uv.y < ubuf.burnProgress) discard;

    vec3 col;
    // Section Logic: Cork (Filter) -> Brand (Ring) -> Body (Paper)
    if (uv.y > 0.85)
        col = ubuf.colorCork.rgb;
    else if (uv.y > 0.82)
        col = ubuf.colorBrand.rgb;
    else
        col = ubuf.colorBody.rgb;

    // Cylinder Shading
    col *= (0.7 + 0.3 * cos(p.x * (0.5/ubuf.cigWidth) * 3.14159));

    float distToBurn = uv.y - ubuf.burnProgress;
    if (distToBurn < 0.06) {
        float n = hash(uv + ubuf.time * 0.1);
        float debris = hash(uv * 20.0 + ubuf.time * 0.5);
        if (debris > 0.96 && distToBurn < 0.02) {
            col = vec3(0.02); // Dark ash/debris
        } else {
            vec3 ash = vec3(0.18 + 0.22 * n);
            float glow = smoothstep(0.04, 0.0, distToBurn);
            vec3 ember = vec3(1.0, 0.2, 0.01) * (ubuf.intensity * 7.0 + 0.4);
            col = mix(col, ash, glow);
            col += ember * glow * (1.0 - abs(p.x) * (1.0/ubuf.cigWidth));
        }
    }
    fragColor = vec4(col, 1.0) * ubuf.qt_Opacity;
}