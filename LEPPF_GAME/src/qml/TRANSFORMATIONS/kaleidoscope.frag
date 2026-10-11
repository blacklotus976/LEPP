#version 310 es
precision highp float;

layout(std140, binding = 0) uniform ubuf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float n; // Number of sides
};

layout(binding = 1) uniform sampler2D source;
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

void main() {
    vec2 uv = qt_TexCoord0 - 0.5;
    float r = length(uv);
    float a = atan(uv.y, uv.x);

    float sides = max(2.0, n);
    float tau = 6.283185;
    a = mod(a, tau / sides);
    a = abs(a - tau / sides / 2.0);

    vec2 new_uv = vec2(r * cos(a), r * sin(a)) + 0.5;
    fragColor = texture(source, new_uv) * qt_Opacity;
}