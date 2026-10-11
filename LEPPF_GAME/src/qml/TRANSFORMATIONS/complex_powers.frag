#version 310 es
precision highp float;

layout(std140, binding = 0) uniform ubuf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float n; // The power parameter
};

layout(binding = 1) uniform sampler2D source;
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
void main() {
    vec2 centered = qt_TexCoord0 - 0.5;
    float r = length(centered);
    float theta = atan(centered.y, centered.x);

    // Apply transformation
    float r_new = pow(r, n);
    float theta_new = theta * n;

    vec2 uv_new = vec2(r_new * cos(theta_new), r_new * sin(theta_new));

    // SCALE DOWN:
    // Since r_max is ~0.707 (diagonal of 0.5x0.5),
    // we need to ensure the new radius fits back into the 0.5 center.
    // If n > 1, the image expands; if n < 1, it shrinks.
    // This multiplier keeps the warp inside the image bounds.
    uv_new /= pow(0.5, n - 1.0);

    fragColor = texture(source, uv_new + 0.5) * qt_Opacity;
}