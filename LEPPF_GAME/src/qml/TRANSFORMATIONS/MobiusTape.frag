#version 310 es
precision highp float;

layout(std140, binding = 0) uniform ubuf {
    mat4  qt_Matrix;
    float qt_Opacity;
    float beta;
    float dt;
    float n;
    float rho;
    float sigma;
};

layout(binding = 1) uniform sampler2D source;
layout(location = 0) in  vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

const float PI  = 3.14159265;
const float TAU = 6.28318530;
const float R   = 1.4;      // smaller radius = less wide horizontally

float mobiusSDF(vec3 p) {
    float u     = atan(p.z, p.x);
    float cosU2 = cos(u * 0.5);
    float sinU2 = sin(u * 0.5);
    float rad   = length(p.xz) - R;
    float v         =  (rad * cosU2 + p.y * sinU2) * 2.0;
    float thickness = -rad * sinU2 + p.y * cosU2;
    return max(abs(thickness) - 0.04, abs(v) - beta);  // 0.04 = thicker tape
}

vec3 mobiusNormal(vec3 p) {
    float e = 0.001;
    return normalize(vec3(
        mobiusSDF(p+vec3(e,0,0)) - mobiusSDF(p-vec3(e,0,0)),
        mobiusSDF(p+vec3(0,e,0)) - mobiusSDF(p-vec3(0,e,0)),
        mobiusSDF(p+vec3(0,0,e)) - mobiusSDF(p-vec3(0,0,e))
    ));
}

void main() {
    vec3 background = vec3(0.01, 0.01, 0.03);
    vec2 uv = (qt_TexCoord0 - 0.5) * 2.0;

    // Closer + higher camera so strip looks squarer and fills frame
    vec3 ro     = vec3(0.0, 2.5, 4.5);
    vec3 target = vec3(0.0, 0.0, 0.0);
    vec3 fwd    = normalize(target - ro);
    vec3 rgt    = normalize(cross(fwd, vec3(0,1,0)));
    vec3 up     = normalize(cross(rgt, fwd));
    // Tighter FOV (3.2 instead of 2.5) = more zoom = strip fills more screen
    vec3 rd     = normalize(uv.x*rgt + uv.y*up + 3.2*fwd);

    vec4 finalCol = vec4(background, 1.0);
    float t = 0.0;

    for (int i = 0; i < 300; i++) {   // more steps for thicker tape accuracy
        vec3  p = ro + rd * t;
        float d = mobiusSDF(p);

        if (d < 0.0005) {   // tighter hit threshold for better resolution
            float u     = atan(p.z, p.x);
            float cosU2 = cos(u * 0.5);
            float sinU2 = sin(u * 0.5);
            float rad   = length(p.xz) - R;
            float v     = (rad * cosU2 + p.y * sinU2) * 2.0;

            float animPhase = fract(n * 0.013) * TAU;
            float animU = u - animPhase;
            animU = animU - TAU * floor((animU + PI) / TAU);

            bool screenHalf = animU < 0.0;

            float texU = 1.0 - (animU / (-PI));
            float texV = (v / beta) * 0.5 + 0.5;
            if (u > 0.0) texV = 1.0 - texV;

            vec3  sn    = mobiusNormal(p);
            float light = 0.45 + 0.55 * abs(dot(sn, normalize(vec3(0.4, 1.2, 0.8))));

            if (screenHalf) {
                finalCol = texture(source, vec2(texU, texV));
            } else {
                // Blue instead of red
                float shade = 0.6 + 0.4 * abs(dot(sn, normalize(vec3(-0.5, 1.0, 0.5))));
                finalCol = vec4(0.06 * shade, 0.15 * shade, 0.82 * shade, 1.0);
            }

            finalCol.rgb *= light;
            break;
        }

        t += d * 0.5 + 0.006;
        if (t > 12.0) break;
    }

    fragColor = finalCol * qt_Opacity;
}

// qsb --glsl "120,150,330,310 es" -b -o mobius.qsb mobius.frag
