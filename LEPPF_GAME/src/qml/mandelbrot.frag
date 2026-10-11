#version 310 es
precision highp float;

layout(std140, binding = 0) uniform qt_ubuf {
    mat4  qt_Matrix;
    float qt_Opacity;
    float centerX;
    float centerY;
    float zoom;
    float ratio;
    float maxIter;
};

layout(location = 0) in  vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

float mandelbrot(float cx, float cy) {
    float x = 0.0, y = 0.0, x2 = 0.0, y2 = 0.0;
    float limit = maxIter;
    for (float i = 0.0; i < limit; i++) {
        y  = 2.0 * x * y + cy;
        x  = x2 - y2 + cx;
        x2 = x * x;
        y2 = y * y;
        if (x2 + y2 > 4.0) {
            float log_zn = log(x2 + y2) * 0.5;
            float nu     = log(log_zn / 0.6931472) / 0.6931472;
            return i + 1.0 - nu;
        }
    }
    return -1.0;
}

vec3 palette(float t) {
    t = clamp(t, 0.0, 1.0);
    vec3 a = vec3(0.5, 0.5, 0.5);
    vec3 b = vec3(0.5, 0.5, 0.5);
    vec3 c = vec3(1.0, 1.0, 1.0);
    vec3 d = vec3(0.00, 0.33, 0.67);
    return a + b * cos(6.28318 * (c * t + d));
}

void main() {
    vec2 uv = qt_TexCoord0 - 0.5;
    uv.x *= ratio;
    float cx = centerX + uv.x * zoom;
    float cy = centerY + uv.y * zoom;
    float e = mandelbrot(cx, cy);
    if (e < 0.0) {
        fragColor = vec4(0.0, 0.0, 0.0, qt_Opacity);
    } else {
        vec3 col = palette(e / maxIter);
        fragColor = vec4(col * qt_Opacity, qt_Opacity);
    }
}

// qsb --glsl "120,150,330,310 es" -b -o mandelbrot.qsb mandelbrot.frag
