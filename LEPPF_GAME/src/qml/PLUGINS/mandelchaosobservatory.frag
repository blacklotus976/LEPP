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
    float colourMode;
    float shapeMode;
};

// noteColourTex: 88x1 texture, each texel = RGB colour for that note index
layout(binding = 1) uniform sampler2D noteColourTex;
// noteActiveTex: 88x1 texture, R=1.0 if note active, R=0.0 if not
layout(binding = 2) uniform sampler2D noteActiveTex;

layout(location = 0) in  vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

vec3 rot(vec3 p) {
    return vec3(
        r00*p.x+r01*p.y+r02*p.z,
        r10*p.x+r11*p.y+r12*p.z,
        r20*p.x+r21*p.y+r22*p.z
    );
}

vec3 triplexPow(vec3 z, float pw) {
    float r=length(z), absPw=max(abs(pw),0.5);
    float theta=acos(clamp(z.z/max(r,0.0001),-1.0,1.0));
    float phi=atan(z.y,z.x), zr=pow(r,absPw);
    theta*=pw; phi*=pw;
    return zr*vec3(sin(theta)*cos(phi),sin(theta)*sin(phi),cos(theta));
}
float triplexDr(vec3 z, float pw, float dr) {
    float r=length(z), absPw=max(abs(pw),0.5);
    return max(pow(r,absPw-1.0)*absPw*dr+1.0,0.001);
}

float sdfBulb(vec3 p, int iters) {
    vec3 z=p; float dr=1.0,r=0.0;
    for(int i=0;i<64;i++){ if(i>=iters)break; r=length(z); if(r>2.0)break;
        dr=triplexDr(z,power,dr); z=triplexPow(z,power)+p; }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}
float sdfSine(vec3 p, int iters) {
    vec3 z=p; float dr=1.0,r=0.0,s=max(abs(power)*0.25,0.1);
    vec3 cp=vec3(sin(p.x*s),sin(p.y*s),sin(p.z*s));
    for(int i=0;i<64;i++){ if(i>=iters)break; r=length(z); if(r>2.0)break;
        dr=triplexDr(z,power,dr); z=triplexPow(z,power)+cp; }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}
float sdfBox(vec3 p, int iters) {
    p*=0.28; float foldR=1.0,minR2=max(0.25,0.5-abs(power)*0.02);
    float scale=max(abs(power)*0.25,1.5); vec3 z=p; float dr=1.0;
    for(int i=0;i<64;i++){ if(i>=iters)break;
        z=clamp(z,-foldR,foldR)*2.0-z;
        float r2=dot(z,z);
        if(r2<minR2){z*=(1.0/minR2);dr*=(1.0/minR2);}
        else if(r2<1.0){z*=(1.0/r2);dr*=(1.0/r2);}
        z=z*scale+p; dr=dr*abs(scale)+1.0; if(length(z)>20.0)break; }
    return (length(z)-abs(scale-1.0))/abs(dr)/0.28;
}
float sdfJulia(vec3 p, int iters) {
    vec3 z=p; float dr=1.0,r=0.0,ang=power*0.15;
    vec3 jC=vec3(0.45*cos(ang),0.45*sin(ang),0.2*sin(ang*0.7));
    for(int i=0;i<64;i++){ if(i>=iters)break; r=length(z); if(r>2.0)break;
        dr=triplexDr(z,8.0,dr); z=triplexPow(z,8.0)+jC; }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}
float sdfShip(vec3 p, int iters) {
    vec3 z=p; float dr=1.0,r=0.0;
    for(int i=0;i<64;i++){ if(i>=iters)break; r=length(z); if(r>2.0)break;
        z=abs(z); dr=triplexDr(z,power,dr); z=triplexPow(z,power)+p; }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}
float sdfCos(vec3 p, int iters) {
    vec3 z=p; float dr=1.0,r=0.0,s=max(abs(power)*0.3,0.1);
    vec3 cp=vec3(cos(p.x*s),cos(p.y*s)*0.8,cos(p.z*s)*0.6);
    for(int i=0;i<64;i++){ if(i>=iters)break; r=length(z); if(r>2.0)break;
        dr=triplexDr(z,power,dr); z=triplexPow(z,power)+cp; }
    return 0.5*log(max(r,0.0001))*max(r,0.0001)/dr;
}

// ── shape 6: MENGER SPONGE ─────────────────────────────────────────────────
// Iterated cube-fold IFS. Power modulates the base box size — low notes →
// dense lattice, high notes → big sparse cells. Architectural, rectilinear.
float sdfMenger(vec3 p, int iters) {
    float baseScale=0.35+abs(power)*0.004; // 0.35..0.53 — bounded, safe
    p*=baseScale;
    vec3 q=abs(p)-vec3(1.0);
    float d=length(max(q,0.0))+min(max(q.x,max(q.y,q.z)),0.0);
    float s=1.0;
    int maxI=min(iters,5);
    for(int i=0;i<5;i++){
        if(i>=maxI) break;
        vec3 a=mod(p*s,2.0)-1.0;
        s*=3.0;
        vec3 r=1.0-3.0*abs(a);
        float da=max(r.x,r.y);
        float db=max(r.y,r.z);
        float dc=max(r.z,r.x);
        float c=(min(da,min(db,dc))-1.0)/s;
        d=max(d,c);
    }
    return d/baseScale;
}

// ── shape 7: APOLLONIAN GASKET ─────────────────────────────────────────────
// Recursively packed spheres. Power drives the sphere-inversion scale —
// gives a beautiful breathing "sea-urchin" effect when chords change.
float sdfApollonian(vec3 p, int iters) {
    float s=1.5+abs(power)*0.005;       // 1.5..1.72 — keep stable
    float scale=1.0;
    int maxI=min(iters,8);
    for(int i=0;i<8;i++){
        if(i>=maxI) break;
        p=-1.0+2.0*fract(0.5*p+0.5);    // lattice fold
        float r2=max(dot(p,p),0.0008);
        float k=s/r2;
        p*=k; scale*=k;
    }
    return 0.25*abs(p.y)/scale;
}

// ── shape 8: KLEINIAN LIMIT SET ────────────────────────────────────────────
// Möbius-transformation foam — translucent, crystalline structure. Power
// controls inversion strength so perfect-fifth intervals tend to make
// the foam "snap to crystal", dissonant ones blur it.
float sdfKleinian(vec3 p, int iters) {
    float k=0.9+abs(power)*0.006;       // 0.9..1.16 — sweet range for limit set
    float scale=1.0;
    int maxI=min(iters,10);
    for(int i=0;i<10;i++){
        if(i>=maxI) break;
        p=-1.0+2.0*fract(0.5*p+0.5);
        float r2=max(dot(p,p),0.0008);
        float kr=k/r2;
        p*=kr; scale*=kr;
    }
    return 0.35*abs(p.z)/scale;
}

float bulb(vec3 p, int iters) {
    vec3 rp=rot(p); int m=int(shapeMode+0.5);
    if(m==1) return sdfSine(rp,iters);
    else if(m==2) return sdfBox(rp,iters);
    else if(m==3) return sdfJulia(rp,iters);
    else if(m==4) return sdfShip(rp,iters);
    else if(m==5) return sdfCos(rp,iters);
    else if(m==6) return sdfMenger(rp,iters);
    else if(m==7) return sdfApollonian(rp,iters);
    else if(m==8) return sdfKleinian(rp,iters);
    return sdfBulb(rp,iters);
}

vec3 calcNorm(vec3 p) {
    float e=0.0008; vec2 k=vec2(1.0,-1.0);
    return normalize(k.xyy*bulb(p+k.xyy*e,6)+k.yyx*bulb(p+k.yyx*e,6)
                    +k.yxy*bulb(p+k.yxy*e,6)+k.xxx*bulb(p+k.xxx*e,6));
}
float calcAO(vec3 p, vec3 n) {
    float occ=0.0,w=1.0;
    for(int i=1;i<=3;i++){float h=float(i)*0.07; occ+=w*(h-bulb(p+n*h,5)); w*=0.5;}
    return clamp(1.0-2.2*occ,0.0,1.0);
}

// ── Texture helpers ───────────────────────────────────────────────────────────
// Sample note colour from 88x1 texture: note 0..87 → texel centre (n+0.5)/88
vec3 noteColour(float n) {
    return texture(noteColourTex, vec2((n+0.5)/88.0, 0.5)).rgb;
}
float noteActive(float n) {
    return texture(noteActiveTex, vec2((n+0.5)/88.0, 0.5)).r;
}

vec3 orbitColour(vec3 p, out float glowMask, out float anyActivef) {
    vec3 z=rot(p);
    float t1=1e5,t2=1e5,t3=1e5,r=0.0;
    for(int i=0;i<10;i++){
        r=length(z); if(r>2.0)break;
        t1=min(t1,length(z.xy)); t2=min(t2,abs(r-0.75)); t3=min(t3,abs(z.y));
        float theta=acos(clamp(z.z/r,-1.0,1.0)), phi=atan(z.y,z.x);
        float zr=pow(r,max(abs(power),0.5));
        theta*=power; phi*=power;
        z=zr*vec3(sin(theta)*cos(phi),sin(theta)*sin(phi),cos(theta))+p;
    }
    float hueIndex=fract(t1*3.0+t2*1.7+t3*2.3+time*0.004);
    // Box / Menger / Apollonian / Kleinian don't have meaningful triplex orbit
    // traps, so colour them by spatial position instead — looks far better.
    int sm=int(shapeMode+0.5);
    if(sm==2 || sm==6 || sm==7 || sm==8)
        hueIndex=fract(length(p)*0.3+p.x*0.1+p.z*0.07+time*0.004);

    // Map hueIndex [0,1] → note index [0,87]
    float noteIdx = clamp(hueIndex*87.0, 0.0, 87.0);
    vec3  natCol  = noteColour(noteIdx);

    // Glow: check ±4 neighbours in note space for active notes
    glowMask=0.0; anyActivef=0.0;
    for(int d=-4; d<=4; d++) {
        float ni = clamp(noteIdx+float(d), 0.0, 87.0);
        float act = noteActive(ni);
        if(act > 0.5) {
            anyActivef = 1.0;
            float dist = abs(noteIdx - ni) / 88.0;   // normalised distance
            float g = smoothstep(0.06, 0.0, dist);
            glowMask = max(glowMask, g);
        }
    }
    // When a note is glowing, blend toward the active note's colour
    if(glowMask > 0.0) {
        for(int d=-4; d<=4; d++) {
            float ni = clamp(noteIdx+float(d), 0.0, 87.0);
            if(noteActive(ni) > 0.5) {
                float dist = abs(noteIdx-ni)/88.0;
                float g = smoothstep(0.06,0.0,dist);
                if(g >= glowMask) natCol = noteColour(ni);
            }
        }
    }
    return natCol;
}

float marchOrbit(vec3 ro, vec3 rd) {
    float t=0.4;
    for(int i=0;i<80;i++){
        float d=bulb(ro+rd*t,7);
        if(d<0.002) return t;
        if(t>6.0)   return -1.0;
        t+=max(d*0.85,0.002);
    }
    return -1.0;
}

void main() {
    vec3 ro=vec3(camX,camY,camZ);
    vec3 fwd=normalize(-ro), up2=vec3(0,1,0);
    vec3 rgt=normalize(cross(fwd,up2));
    up2=cross(rgt,fwd);
    vec2 uv=qt_TexCoord0-0.5; uv.x*=aspect;
    vec3 rd=normalize(fwd+uv.x*rgt+uv.y*up2);

    float t=marchOrbit(ro,rd);
    vec3 col=vec3(0.0);

    if(t>0.0){
        vec3 p=ro+rd*t, n=calcNorm(p);
        float occ=calcAO(p,n), glowMask, anyActivef;
        vec3 natCol=orbitColour(p,glowMask,anyActivef);

        vec3 displayCol;
        if(colourMode<0.5){
            displayCol=natCol*(anyActivef>0.5?(1.0+glowMask*0.9):1.0);
        } else {
            float lum=dot(natCol,vec3(0.299,0.587,0.114));
            vec3 grey=vec3(lum*0.55);
            displayCol=anyActivef>0.5?mix(grey,natCol*1.15,glowMask*glowMask):grey;
        }
        vec3 lig=normalize(vec3(0.8,0.5,0.4));
        float dif=clamp(dot(n,lig),0.0,1.0);
        float spe=pow(clamp(dot(reflect(-lig,n),-rd),0.0,1.0),32.0);
        float rim=pow(1.0-clamp(dot(n,-rd),0.0,1.0),3.0)*0.12;
        col =displayCol*(dif*0.85+0.1)*occ;
        col+=vec3(1.0,0.95,0.85)*spe*0.45*occ;
        col+=displayCol*rim*occ;
    }
    col=pow(clamp(col,0.0,1.0),vec3(0.4545));
    fragColor=vec4(col*qt_Opacity,qt_Opacity);
}

// Recompile:
//   "..\..\.venv\Lib\site-packages\PySide6\qsb.exe" --glsl "120,150,330,310 es" -b -o mandelchaosobservatory.qsb mandelchaosobservatory.frag
// "C:\Users\james\PycharmProjects\LEPP\.venv\Lib\site-packages\PySide6\qsb.exe" --glsl "120,150,330,310 es" -b -o mandelchaosobservatory.qsb mandelchaosobservatory.frag
