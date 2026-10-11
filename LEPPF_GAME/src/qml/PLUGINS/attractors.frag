#version 310 es
precision highp float;

layout(std140, binding = 0) uniform qt_ubuf {
    mat4  qt_Matrix;
    float qt_Opacity;
    float aspect;
    float time;        // advances continuously — drives the flow
    float r00; float r01; float r02;
    float r10; float r11; float r12;
    float r20; float r21; float r22;
    float brightness;
    float colourMode;
    float screenW;
    float screenH;
    float tailLen;     // how many points visible at once (0..1 fraction of total)
};

// trajectoryTex: 128x80 = 10240 baked points
// RGB = normalised xyz, A = base hue
layout(binding = 1) uniform sampler2D trajectoryTex;
layout(binding = 2) uniform sampler2D noteColourTex;
layout(binding = 3) uniform sampler2D noteActiveTex;

layout(location = 0) in  vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

vec3 camRot(vec3 p) {
    return vec3(
        r00*p.x+r01*p.y+r02*p.z,
        r10*p.x+r11*p.y+r12*p.z,
        r20*p.x+r21*p.y+r22*p.z);
}

void main() {
    vec2 uv = qt_TexCoord0 - 0.5;
    uv.x *= aspect;

    // Pixel-size threshold — 2 pixels wide
    float pxSize = 2.2 / screenH;

    vec3  colAccum = vec3(0.0);
    float alpAccum = 0.0;

    // Head of the snake: which trajectory index is currently at the front
    // Advances with time so the trail moves forward along the attractor
    float head     = fract(time * 0.00004);   // 0..1, cycles continuously
    float tail     = tailLen;                  // fraction of trajectory shown

    float hueShift = fract(time * 0.000015);

    // Sample 10240 points — 128x80 texture
    for (int py = 0; py < 80; py++) {
        for (int px = 0; px < 128; px++) {
            // Trajectory index 0..1
            float idx = (float(py*128 + px) + 0.5) / 10240.0;

            // Is this point inside the current visible window?
            // Window: [head - tail, head], wrapping around
            float rel = fract(idx - head + 1.0);   // distance behind head
            if (rel > tail) continue;               // outside window — skip

            vec2 tc    = vec2((float(px)+0.5)/128.0, (float(py)+0.5)/80.0);
            vec4 pdata = texture(trajectoryTex, tc);

            vec3  pos = pdata.xyz * 2.0 - 1.0;
            float hue = fract(pdata.w + hueShift);

            pos = camRot(pos);

            float depth = pos.z * 0.3 + 1.1;
            vec2  proj  = pos.xy / max(depth, 0.2) * 0.88;
            vec2  diff  = uv - proj;
            float dist  = length(diff);

            if (dist > pxSize) continue;

            // Fade tail end — points far behind head fade out
            float ageFade = 1.0 - (rel / tail);
            ageFade = ageFade * ageFade;  // quadratic fade

            float noteIdx = hue * 87.0;
            vec3  natCol  = texture(noteColourTex,
                                    vec2((noteIdx+0.5)/88.0, 0.5)).rgb;

            float anyActive=0.0, glowMask=0.0;
            for (int d=-2; d<=2; d++) {
                float ni=clamp(noteIdx+float(d),0.0,87.0);
                if(texture(noteActiveTex,vec2((ni+0.5)/88.0,0.5)).r>0.5){
                    anyActive=1.0;
                    glowMask=max(glowMask,smoothstep(0.04,0.0,abs(float(d))/88.0));
                }
            }

            vec3 pCol;
            if(colourMode<0.5){
                pCol=natCol*(anyActive>0.5?1.0+glowMask*2.5:1.0);
            } else {
                float lum=dot(natCol,vec3(0.299,0.587,0.114));
                pCol=anyActive>0.5?mix(vec3(lum*0.15),natCol*1.8,glowMask):vec3(lum*0.15);
            }

            float alpha = (1.0 - smoothstep(0.0, pxSize, dist)) * ageFade;
            float w = alpha * brightness / max(depth, 0.2);
            colAccum += pCol * w * (1.0-alpAccum);
            alpAccum += w * (1.0-alpAccum) * 0.4;
            if(alpAccum > 0.97) break;
        }
        if(alpAccum > 0.97) break;
    }

    vec3 col = pow(clamp(colAccum,0.0,1.0), vec3(0.4545));
    fragColor = vec4(col*qt_Opacity, qt_Opacity);
}

// qsb --glsl "120,150,330,310 es" -b -o attractor.qsb attractor.frag
