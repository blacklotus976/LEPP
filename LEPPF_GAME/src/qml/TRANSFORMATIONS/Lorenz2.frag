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

void main() {
    float gradient = length(qt_TexCoord0 - 0.5);
    vec3 bg = mix(vec3(0.05, 0.10, 0.25), vec3(0.01, 0.02, 0.05), gradient);

    vec2  uv   = (qt_TexCoord0 - 0.5) * 2.0;
    float time = n;

    // Closer camera — was 120, now 55 — butterfly fills the frame
    vec3 target = vec3(0.0, 0.0, 25.0);
    vec3 ro     = vec3(sin(time*0.15)*15.0, 100.0, 25.0 + cos(time*0.15)*8.0);
    vec3 fwd    = normalize(target - ro);
    vec3 right  = normalize(cross(fwd, vec3(0.0, 0.0, 1.0)));
    vec3 up     = normalize(cross(right, fwd));
    // Tighter FOV (3.5 instead of 2.5) — more zoom
    vec3 rd     = normalize(uv.x * right + uv.y * up + 3.5 * fwd);

    vec4 accum = vec4(0.0);
    float t = 5.0;

    for (int i = 0; i < 120; i++) {   // more steps for denser fill
        vec3 p = ro + rd * t;

        float dx    = sigma * (p.y - p.x);
        float dy    = p.x * (rho - p.z) - p.y;
        float dz    = p.x * p.y - beta * p.z;
        float speed = length(vec3(dx, dy, dz));

        float mask = smoothstep(8.0, 25.0, speed)
                   * smoothstep(200.0, 80.0, speed);

        float inBounds = step(-26.0, p.x) * step(p.x, 26.0)
                       * step(-28.0, p.y) * step(p.y, 28.0)
                       * step(  0.0, p.z) * step(p.z, 52.0);
        mask *= inBounds;

        if (mask > 0.05) {   // lower threshold = more pixels lit
            // Spatial mapping — screen content maps to attractor position
            float texU = clamp(p.x / 26.0 * 0.5 + 0.5, 0.0, 1.0);
            float texV = clamp(1.0 - p.z / 52.0, 0.0, 1.0);

            // Animate flow along attractor
            vec2 flowDir = normalize(vec2(dx, dz));
            vec2 texCoord = fract(vec2(texU, texV) + flowDir * dt * time * 8.0);
            vec4 px = texture(source, texCoord);

            // Boost: multiply mask strength so screen content shows brighter
            float depth  = clamp(1.0 - t / 100.0, 0.3, 1.0);
            float weight = mask * depth * 0.35;   // was 0.18 — much brighter

            // Boost contrast: push dark areas darker, bright areas brighter
            px.rgb = pow(px.rgb, vec3(0.7));      // gamma lift — more visible

            accum += px * weight * (1.0 - accum.a);
            if (accum.a > 0.95) break;
        }

        t += 1.0;   // smaller step = finer sampling
        if (t > 130.0) break;
    }

    // Boost final composite — was just mix, now amplify the accum
    vec3 boosted = accum.rgb * 1.8;   // direct brightness boost
    vec3 final   = mix(bg, boosted, clamp(accum.a * 1.5, 0.0, 1.0));
    fragColor    = vec4(clamp(final, 0.0, 1.0), 1.0) * qt_Opacity;
}

// qsb --glsl "120,150,330,310 es" -b -o lorenz.qsb lorenz.frag
