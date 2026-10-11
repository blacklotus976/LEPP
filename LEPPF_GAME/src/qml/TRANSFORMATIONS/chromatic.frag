#version 310 es
precision highp float;

layout(std140, binding = 0) uniform ubuf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float n; // Separation amount
};

layout(binding = 1) uniform sampler2D source;
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

void main() {
    vec2 uv = qt_TexCoord0;
    vec2 dist = uv - 0.5;

    float r = texture(source, uv - dist * n).r;
    float g = texture(source, uv).g;
    float b = texture(source, uv + dist * n).b;

    fragColor = vec4(r, g, b, 1.0) * qt_Opacity;
}