#version 310 es
precision highp float;

layout(std140, binding = 0) uniform ubuf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float n; // Distortion strength
};

layout(binding = 1) uniform sampler2D source;
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

void main() {
    vec2 uv = qt_TexCoord0 - 0.5;
    float r = length(uv);

    // Distort radius: r = r + n * r^3
    uv *= 1.0 + n * r * r;
    vec2 final_uv = uv + 0.5;

    if (final_uv.x < 0.0 || final_uv.x > 1.0 || final_uv.y < 0.0 || final_uv.y > 1.0) {
        fragColor = vec4(0.0, 0.0, 0.0, 1.0);
    } else {
        fragColor = texture(source, final_uv) * qt_Opacity;
    }
}