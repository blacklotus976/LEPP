#version 310 es
precision highp float;

layout(std140, binding = 0) uniform qt_ubuf {
    mat4  qt_Matrix;
    float qt_Opacity;
    float camX; float camY; float camZ;
    float power;
    float time;
    float aspect;
    float r00; float r01; float r02;
    float r10; float r11; float r12;
    float r20; float r21; float r22;
    float nc0r; float nc0g; float nc0b;
    float nc1r; float nc1g; float nc1b;
    float nc2r; float nc2g; float nc2b;
    float nc3r; float nc3g; float nc3b;
    float nc4r; float nc4g; float nc4b;
    float nc5r; float nc5g; float nc5b;
    float nc6r; float nc6g; float nc6b;
    float nc7r; float nc7g; float nc7b;
    float nc8r; float nc8g; float nc8b;
    float nc9r; float nc9g; float nc9b;
    float na0; float na1; float na2; float na3; float na4;
    float na5; float na6; float na7; float na8; float na9;
    float colourMode;
    float shapeMode;   // 0=bulb 1=sine 2=box 3=julia 4=ship 5=cos
};

layout(location = 0) in  vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

vec3 rot(vec3 p) {
    return vec3(
        r00*p.x+r01*p.y+r02*p.z,
        r10*p.x+r11*p.y+r12*p.z,
        r20*p.x+r21*p.y+r22*p.z
    );
}

// ── Shared: triplex power (used by modes 0,1,3,4,5) ──────────────────────────
vec3 triplexPow(vec3 z, float pw) {
    float r     = length(z);
    float absPw = max(abs(pw), 0.5);
    float theta = acos(clamp(z.z/max(r,0.0001), -1.0, 1.0));
    float phi   = atan(z.y, z.x);
    float zr    = pow(r, absPw);
    theta *= pw; phi *= pw;
    return zr * vec3(sin(theta)*cos(phi), sin(theta)*sin(phi), cos(theta));
}

float triplexDr(vec3 z, float pw, float dr) {
    float r     = length(z);
    float absPw = max(abs(pw), 0.5);
    return max(pow(r, absPw-1.0)*absPw*dr + 1.0, 0.001);
}

// ── MODE 0: Classic Mandelbulb ────────────────────────────────────────────────
float sdfBulb(vec3 p, int iters) {
    vec3  z  = p;
    float dr = 1.0, r = 0.0;
    for (int i=0; i<64; i++) {
        if (i>=iters) break;
        r = length(z);
        if (r>2.0) break;
        dr = triplexDr(z, power, dr);
        z  = triplexPow(z, power) + p;
    }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}

// ── MODE 1: Sine Mandelbulb — z→zⁿ + sin(p·s) ────────────────────────────────
// The constant term is warped by sine, creating rippling surface corrugations
float sdfSine(vec3 p, int iters) {
    vec3  z  = p;
    float dr = 1.0, r = 0.0;
    float s  = max(abs(power)*0.25, 0.1);   // sine scale tied to power
    vec3  cp = vec3(sin(p.x*s), sin(p.y*s), sin(p.z*s));   // sinusoidal constant
    for (int i=0; i<64; i++) {
        if (i>=iters) break;
        r = length(z);
        if (r>2.0) break;
        dr = triplexDr(z, power, dr);
        z  = triplexPow(z, power) + cp;     // add sine-warped constant
    }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}

// ── MODE 2: Mandelbox — fold + scale + add ────────────────────────────────────
// Creates cubic crystalline architecture — all right angles, fractally detailed
float sdfBox(vec3 p, int iters) {
    p *= 0.28;
    float foldR  = 1.0;
    float minR2  = max(0.25, 0.5 - abs(power)*0.02);
    float scale  = max(abs(power)*0.25, 1.5);
    vec3  z      = p;
    float dr     = 1.0;

    for (int i=0; i<64; i++) {
        if (i>=iters) break;
        // Box fold: reflect if outside [-foldR, foldR]
        z = clamp(z, -foldR, foldR)*2.0 - z;
        // Sphere fold
        float r2 = dot(z,z);
        if (r2 < minR2)       { z *= (1.0/minR2); dr *= (1.0/minR2); }
        else if (r2 < 1.0)    { z *= (1.0/r2);    dr *= (1.0/r2);    }
        // Scale and translate
        z  = z*scale + p;
        dr = dr*abs(scale) + 1.0;
        if (length(z) > 20.0) break;
    }
    return (length(z)-abs(scale-1.0)) / abs(dr) / 0.28;
}

// ── MODE 3: Juliabulb — fixed c, vary starting point ─────────────────────────
// c is fixed at a point that produces a connected Julia set
// Power shifts which Julia we're in — each value is a different shape
float sdfJulia(vec3 p, int iters) {
    vec3  z  = p;
    float dr = 1.0, r = 0.0;
    // Julia constant — varies with power to explore different Julia sets
    float ang  = power * 0.15;
    vec3  juliaC = vec3(0.45*cos(ang), 0.45*sin(ang), 0.2*sin(ang*0.7));
    for (int i=0; i<64; i++) {
        if (i>=iters) break;
        r = length(z);
        if (r>2.0) break;
        dr = triplexDr(z, 8.0, dr);   // fixed power 8 for Julia
        z  = triplexPow(z, 8.0) + juliaC;   // fixed c, not p
    }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}

// ── MODE 4: Burning Ship 3D — absolute value fold before power ────────────────
// Takes |x|, |y|, |z| before the spherical computation — creates hard folds
// Looks angular, harsh, ship-like silhouette
float sdfShip(vec3 p, int iters) {
    vec3  z  = p;
    float dr = 1.0, r = 0.0;
    for (int i=0; i<64; i++) {
        if (i>=iters) break;
        r = length(z);
        if (r>2.0) break;
        // Burning ship: absolute value fold
        z = abs(z);
        dr = triplexDr(z, power, dr);
        z  = triplexPow(z, power) + p;
    }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}

// ── MODE 5: Cosine Mandelbulb — z→zⁿ + cos(p·s) ─────────────────────────────
// Similar to sine but cosine phase shift — different surface character
// More rounded cavities, nested bubble-like structure
float sdfCos(vec3 p, int iters) {
    vec3  z  = p;
    float dr = 1.0, r = 0.0;
    float s  = max(abs(power)*0.3, 0.1);
    vec3  cp = vec3(cos(p.x*s), cos(p.y*s)*0.8, cos(p.z*s)*0.6);
    for (int i=0; i<64; i++) {
        if (i>=iters) break;
        r = length(z);
        if (r>2.0) break;
        dr = triplexDr(z, power, dr);
        z  = triplexPow(z, power) + cp;
    }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}

// ── Dispatch to correct SDF ───────────────────────────────────────────────────
float bulb(vec3 p, int iters) {
    vec3 rp = rot(p);
    int  m  = int(shapeMode + 0.5);
    if      (m==1) return sdfSine (rp, iters);
    else if (m==2) return sdfBox  (rp, iters);
    else if (m==3) return sdfJulia(rp, iters);
    else if (m==4) return sdfShip (rp, iters);
    else if (m==5) return sdfCos  (rp, iters);
    else           return sdfBulb (rp, iters);  // mode 0 default
}

vec3 calcNorm(vec3 p) {
    float e = 0.0008;
    vec2  k = vec2(1.0, -1.0);
    return normalize(
        k.xyy*bulb(p+k.xyy*e,6) +
        k.yyx*bulb(p+k.yyx*e,6) +
        k.yxy*bulb(p+k.yxy*e,6) +
        k.xxx*bulb(p+k.xxx*e,6)
    );
}

float calcAO(vec3 p, vec3 n) {
    float occ=0.0, w=1.0;
    for (int i=1; i<=3; i++) {
        float h=float(i)*0.07;
        occ += w*(h - bulb(p+n*h, 5));
        w   *= 0.5;
    }
    return clamp(1.0-2.2*occ, 0.0, 1.0);
}

vec3 orbitColour(vec3 p, out float glowMask, out float anyActivef) {
    vec3 z = rot(p);
    float t1=1e5, t2=1e5, t3=1e5, r=0.0;
    for (int i=0; i<10; i++) {
        r=length(z); if(r>2.0) break;
        t1=min(t1, length(z.xy));
        t2=min(t2, abs(r-0.75));
        t3=min(t3, abs(z.y));
        float theta=acos(clamp(z.z/r,-1.0,1.0));
        float phi=atan(z.y,z.x);
        float zr=pow(r,max(abs(power),0.5));
        theta*=power; phi*=power;
        z=zr*vec3(sin(theta)*cos(phi),sin(theta)*sin(phi),cos(theta))+p;
    }
    float hueIndex = fract(t1*3.0 + t2*1.7 + t3*2.3 + time*0.004);
    if (int(shapeMode+0.5)==2) {
        hueIndex = fract(length(p)*0.3 + p.x*0.1 + p.z*0.07 + time*0.004);
    }

    vec3 noteColors[10];
    noteColors[0]=vec3(nc0r,nc0g,nc0b); noteColors[1]=vec3(nc1r,nc1g,nc1b);
    noteColors[2]=vec3(nc2r,nc2g,nc2b); noteColors[3]=vec3(nc3r,nc3g,nc3b);
    noteColors[4]=vec3(nc4r,nc4g,nc4b); noteColors[5]=vec3(nc5r,nc5g,nc5b);
    noteColors[6]=vec3(nc6r,nc6g,nc6b); noteColors[7]=vec3(nc7r,nc7g,nc7b);
    noteColors[8]=vec3(nc8r,nc8g,nc8b); noteColors[9]=vec3(nc9r,nc9g,nc9b);

    float noteActive[10];
    noteActive[0]=na0; noteActive[1]=na1; noteActive[2]=na2; noteActive[3]=na3;
    noteActive[4]=na4; noteActive[5]=na5; noteActive[6]=na6; noteActive[7]=na7;
    noteActive[8]=na8; noteActive[9]=na9;

    float bestDist=1e9; int bestNote=0;
    for (int i=0; i<10; i++) {
        float noteFrac=(float(i)+0.5)/10.0;
        float d=abs(hueIndex-noteFrac); d=min(d,1.0-d);
        if(d<bestDist){bestDist=d;bestNote=i;}
    }
    float totalGlow=0.0; anyActivef=0.0;
    for (int i=0; i<10; i++) {
        if(noteActive[i]>0.5){
            anyActivef=1.0;
            float noteFrac=(float(i)+0.5)/10.0;
            float d=abs(hueIndex-noteFrac); d=min(d,1.0-d);
            totalGlow=max(totalGlow,smoothstep(0.13,0.0,d));
        }
    }
    glowMask=totalGlow;
    return noteColors[bestNote];
}

float marchOrbit(vec3 ro, vec3 rd) {
    float t = 0.4;
    float maxT = 6.0;  // box needs larger range
    for (int i=0; i<80; i++) {
        float d = bulb(ro+rd*t, 7);
        if (d < 0.002) return t;
        if (t > maxT)  return -1.0;
        t += max(d*0.85, 0.002);
    }
    return -1.0;
}

void main() {
    vec3 ro  = vec3(camX, camY, camZ);
    vec3 fwd = normalize(-ro);
    vec3 up2 = vec3(0.0, 1.0, 0.0);
    vec3 rgt = normalize(cross(fwd, up2));
    up2 = cross(rgt, fwd);
    vec2 uv = qt_TexCoord0 - 0.5;
    uv.x *= aspect;
    vec3 rd = normalize(fwd + uv.x*rgt + uv.y*up2);

    float t = marchOrbit(ro, rd);
    vec3 col = vec3(0.0);

    if (t > 0.0) {
        vec3  p   = ro+rd*t;
        vec3  n   = calcNorm(p);
        float occ = calcAO(p, n);

        float glowMask, anyActivef;
        vec3  natCol = orbitColour(p, glowMask, anyActivef);

        vec3 displayCol;
        if (colourMode < 0.5) {
            float pulse = anyActivef>0.5 ? (1.0+glowMask*0.9) : 1.0;
            displayCol = natCol*pulse;
        } else {
            float lum  = dot(natCol, vec3(0.299,0.587,0.114));
            vec3  grey = vec3(lum*0.55);
            displayCol = anyActivef>0.5 ? mix(grey,natCol*1.15,glowMask*glowMask) : grey;
        }

        vec3  lig = normalize(vec3(0.8,0.5,0.4));
        float dif = clamp(dot(n,lig),0.0,1.0);
        float spe = pow(clamp(dot(reflect(-lig,n),-rd),0.0,1.0),32.0);
        float rim = pow(1.0-clamp(dot(n,-rd),0.0,1.0),3.0)*0.12;

        col  = displayCol*(dif*0.85+0.1)*occ;
        col += vec3(1.0,0.95,0.85)*spe*0.45*occ;
        col += displayCol*rim*occ;
    }

    col = pow(clamp(col,0.0,1.0),vec3(0.4545));
    fragColor = vec4(col*qt_Opacity, qt_Opacity);
}

// qsb --glsl "120,150,330,310 es" -b -o mandelbulb.qsb mandelbulb.frag
