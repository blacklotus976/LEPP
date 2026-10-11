#version 310 es
precision highp float;

layout(std140, binding = 0) uniform ubuf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float n; // Animation Time (0.0 to 1.0)
};

layout(binding = 1) uniform sampler2D source;
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

void main() {
    vec2 uv = qt_TexCoord0;
    // Use sine waves based on Time (n) to shift the UVs
    float wave = sin(uv.y * 10.0 + n * 6.28) * 0.02;
    uv.x += wave;

    fragColor = texture(source, uv) * qt_Opacity;
}