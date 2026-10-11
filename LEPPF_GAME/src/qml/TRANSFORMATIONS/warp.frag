#version 310 es
precision highp float;

layout(std140, binding = 0) uniform ubuf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float ratio;
    float innerRadius;
    float outerRadius;
};

layout(binding = 1) uniform sampler2D source;
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

void main() {
    // NO FALLBACKS. If these are 0.0, the shader logic must handle it or fail gracefully.
    vec2 uv = qt_TexCoord0;
    vec2 centered = uv - 0.5;

    // If ratio is 0.0, this will effectively collapse the X axis
    centered.x *= ratio;

    float r = length(centered);

    // If innerRadius or outerRadius are 0.0, the ring will disappear (which is correct for "failure")
    if (r < innerRadius || r > outerRadius) discard;

    float angle = atan(centered.y, centered.x);
    // Avoid division by zero if outerRadius - innerRadius is 0.0
    float range = outerRadius - innerRadius;
    vec2 finalUV = vec2((angle / 6.2831853) + 0.5, (r - innerRadius) / (range > 0.0 ? range : 1.0));

    fragColor = texture(source, finalUV) * qt_Opacity;
}
//C:\Qt\6.8.3\mingw_64\bin\qsb.exe --glsl "120,150,330,310 es" -b -o  mandelchaosobservatory.qsb mandelchaosobservatory.frag
 //warp.qsb warp.frag
