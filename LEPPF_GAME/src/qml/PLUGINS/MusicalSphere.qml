import QtQuick 6.5
import QtQuick.Controls 6.5
import QtWebEngine 6.5
import "../PLUGIN_INTERFACES"

Plugin2DInterface {
    id: root
    pluginName: "Musical Sphere"
    bgColor: "#06060f"

    property bool pageReady:      false
    property int  activeMode:     0
    property bool showSettings:   false
    property real globalMaxLength: 1.5

    // ── Note name → { pc: 0..11, keyIndex: 0..87 } ──────────────────────────
    function noteToInfo(noteName) {
        var s = noteName.trim()
        if (s.startsWith("pedal") || s.startsWith("petal")) return null
        var m = s.match(/^([A-Ga-g])([#b]*)(-?\d+)$/)
        if (!m) return null
        var lpc = { C:0, D:2, E:4, F:5, G:7, A:9, B:11 }
        var pc = lpc[m[1].toUpperCase()]
        if (pc === undefined) return null
        for (var i = 0; i < m[2].length; i++) {
            if (m[2][i] === '#') pc++; else pc--
        }
        pc = ((pc % 12) + 12) % 12
        var midi = (parseInt(m[3], 10) + 1) * 12 + pc
        if (midi < 21 || midi > 108) return null
        return { pc: pc, keyIndex: midi - 21 }
    }

    function sendSettingsToWeb() {
        if (!pageReady) return
        view.runJavaScript("updateSettings(" + globalMaxLength + ")")
    }

    function onNoteEvent(note, isPressed) {
        if (!pageReady) return
        var info = noteToInfo(note)
        if (!info) return
        // Direct 1-to-1: each of the 88 piano keys → its own Fibonacci peak
        view.runJavaScript("setKey(" + info.keyIndex + "," + (isPressed ? "true" : "false") + ")")
    }

    // ── WebEngine view ───────────────────────────────────────────────────────
    WebEngineView {
        id: view
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: showSettings ? settingsPanel.left : parent.right
        anchors.bottom: parent.bottom
        backgroundColor: "#06060f"
        settings.javascriptEnabled: true
        settings.localContentCanAccessRemoteUrls: true
        settings.allowRunningInsecureContent: true
        Component.onCompleted: loadHtml(htmlContent)
        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus) {
                root.pageReady = true
                root.sendSettingsToWeb()
            }
        }

        property string htmlContent: `<!DOCTYPE html>
<html><head><meta charset='utf-8'>
<style>
*{margin:0;padding:0;box-sizing:border-box}
body{background:#06060f;overflow:hidden;width:100vw;height:100vh}
canvas{display:block;position:fixed;top:0;left:0}
#lbl{
  position:fixed;top:14px;right:16px;
  font:12px 'Courier New',monospace;letter-spacing:1.5px;
  color:rgba(100,160,255,0.65);
  background:rgba(6,6,20,0.75);
  border:1px solid rgba(40,80,180,0.35);
  padding:5px 12px;border-radius:4px;pointer-events:none
}
</style>

<script id='shaderA_vert' type='x-shader/x-vertex'>
vec3 normPos = normalize(position);
float max_d = u_baseR;
for(int i=0; i<88; i++) {
    float len = u_radLens[i] * u_mults[i];
    if(len > 0.0) {
        float D = u_baseR + (u_globalMax * len);
        float cos_alpha = u_baseR / D;
        float alpha = acos(clamp(cos_alpha, -1.0, 1.0));
        float cos_theta = dot(normPos, u_dirs[i]);
        float theta = acos(clamp(cos_theta, -1.0, 1.0));
        if(theta < alpha) {
            float d = u_baseR / cos(alpha - theta);
            max_d = max(max_d, d);
        }
    }
}
vStretch = (max_d - u_baseR) / u_globalMax;
vec3 transformed = normPos * max_d;
<\/script>

<script id='shader_heatmap_frag' type='x-shader/x-fragment'>
vec3 getTensionColor(float t) {
    t = clamp(t, 0.0, 1.0);
    if(t < 0.25) return mix(vec3(0.05, 0.18, 0.85), vec3(0.05, 0.70, 0.85), t/0.25);
    else if(t < 0.5) return mix(vec3(0.05, 0.70, 0.85), vec3(0.90, 0.95, 0.0), (t-0.25)/0.25);
    else if(t < 0.75) return mix(vec3(0.90, 0.95, 0.0), vec3(1.0, 0.45, 0.0), (t-0.5)/0.25);
    else return vec3(1.0, 0.45, 0.0);
}
<\/script>

<script id='shaderB_vel' type='x-shader/x-fragment'>
uniform float u_radLens[88];
uniform float u_mults[88];
uniform vec3  u_dirs[88];
uniform float u_globalMax;
uniform float u_baseR;
void main() {
    vec2 uv = gl_FragCoord.xy / resolution.xy;
    vec4 posData = texture2D(texturePosition, uv);
    float vel = texture2D(textureVelocity, uv).r;
    float current_radius = posData.r;
    vec3 normPos = posData.gba;

    float target_d = u_baseR;
    for(int i=0; i<88; i++) {
        float len = u_radLens[i] * u_mults[i];
        if(len > 0.0) {
            float D     = u_baseR + (u_globalMax * len);
            float alpha = acos(clamp(u_baseR / D, -1.0, 1.0));
            float theta = acos(clamp(dot(normPos, u_dirs[i]), -1.0, 1.0));
            if(theta < alpha) {
                float d = u_baseR / cos(alpha - theta);
                target_d = max(target_d, d);
            }
        }
    }

    float accel  = (target_d - current_radius) * 0.22;
    float newVel = (vel + accel) * 0.82;
    gl_FragColor = vec4(newVel, 0.0, 0.0, 1.0);
}
<\/script>

<script id='shaderB_pos' type='x-shader/x-fragment'>
uniform float u_baseR;
void main() {
    vec2 uv = gl_FragCoord.xy / resolution.xy;
    vec4 posData = texture2D(texturePosition, uv);
    float vel = texture2D(textureVelocity, uv).r;
    float new_radius = posData.r + vel;
    if(new_radius < u_baseR) { new_radius = u_baseR; }
    gl_FragColor = vec4(new_radius, posData.gba);
}
<\/script>

<script id='shaderB_vert' type='x-shader/x-vertex'>
vec4 posData = texture2D(texturePosition, uv);
float r = posData.r;
vec3 normPos = posData.gba;
vStretch = (r - u_baseR) / u_globalMax;
vec3 transformed = normPos * r;
<\/script>

</head><body>
<div id='lbl'>MODE A — GPU EXACT TAUT</div>
<script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'><\/script>
<script src='https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/misc/GPUComputationRenderer.js'><\/script>
<script>

// ── 88 Fibonacci-sphere directions, one per piano key ────────────────────────
var N_KEYS = 88;
var keyHeld = new Array(N_KEYS).fill(false);
var radLens = new Array(N_KEYS).fill(0);
var mode    = 0;
window._radLens = radLens;

var globalMax = 1.5;
// All peaks equal weight — can be overridden via updateSettings in future
var mults     = new Array(N_KEYS).fill(1.0);
// Rotation force increases linearly from bass → treble (1.0 → 3.0)
var rotForces = (function() {
    var a = [];
    for(var i = 0; i < N_KEYS; i++) a.push(1.0 + (i / (N_KEYS - 1)) * 2.0);
    return a;
})();

var DIRS = (function() {
    var phi = Math.PI * (3 - Math.sqrt(5)), a = [];
    for(var i = 0; i < N_KEYS; i++) {
        var y = 1 - (i / (N_KEYS - 1)) * 2;
        var r = Math.sqrt(Math.max(0, 1 - y * y));
        var t = phi * i;
        a.push(new THREE.Vector3(Math.cos(t)*r, y, Math.sin(t)*r).normalize());
    }
    return a;
})();

var BASE_R = 1.8;

// ── Renderer / Scene / Camera ─────────────────────────────────────────────────
var renderer = new THREE.WebGLRenderer({antialias: true});
renderer.setPixelRatio(devicePixelRatio);
renderer.setSize(innerWidth, innerHeight);
renderer.setClearColor(0x06060f, 1);
document.body.appendChild(renderer.domElement);
renderer.domElement.style.cssText = 'position:fixed;top:0;left:0;';

var scene  = new THREE.Scene();
var camera = new THREE.PerspectiveCamera(52, innerWidth/innerHeight, 0.1, 200);
camera.position.set(0, 0, 5.8);
scene.add(new THREE.AmbientLight(0x223355, 1.2));
var dl = new THREE.DirectionalLight(0x6699dd, 1.0);
dl.position.set(4, 6, 5); scene.add(dl);
var dl2 = new THREE.DirectionalLight(0xff4422, 0.3);
dl2.position.set(-4, -3, -4); scene.add(dl2);

var solidSphereGeo = new THREE.SphereGeometry(BASE_R * 0.98, 32, 32);
var solidSphereMat = new THREE.MeshPhongMaterial({
    color: 0x112244, transparent: true, opacity: 0.5, wireframe: true
});
var solidSphere = new THREE.Mesh(solidSphereGeo, solidSphereMat);
scene.add(solidSphere);

// ── Shared uniforms (88-element arrays) ───────────────────────────────────────
var sharedUniforms = {
    u_radLens:   { value: radLens   },
    u_dirs:      { value: DIRS      },
    u_globalMax: { value: globalMax },
    u_mults:     { value: mults     },
    u_baseR:     { value: BASE_R    }
};

// ── MODE A: EXACT TAUT SHEET ──────────────────────────────────────────────────
var sheetGeo = new THREE.SphereGeometry(BASE_R, 256, 128);
var sheetMat = new THREE.MeshPhongMaterial({
    side: THREE.DoubleSide, transparent: true, opacity: 0.95,
    shininess: 90, specular: new THREE.Color(0x4466cc)
});

sheetMat.onBeforeCompile = function(shader) {
    shader.uniforms.u_radLens   = sharedUniforms.u_radLens;
    shader.uniforms.u_dirs      = sharedUniforms.u_dirs;
    shader.uniforms.u_globalMax = sharedUniforms.u_globalMax;
    shader.uniforms.u_mults     = sharedUniforms.u_mults;
    shader.uniforms.u_baseR     = sharedUniforms.u_baseR;
    sheetMat.userData.shader    = shader;

    shader.vertexShader = 'uniform float u_radLens[88];\\nuniform vec3 u_dirs[88];\\nuniform float u_globalMax;\\nuniform float u_mults[88];\\nuniform float u_baseR;\\nvarying float vStretch;\\n' + shader.vertexShader;
    shader.vertexShader = shader.vertexShader.replace(
        '#include <begin_vertex>',
        document.getElementById('shaderA_vert').textContent
    );
    shader.fragmentShader = 'varying float vStretch;\\n' + document.getElementById('shader_heatmap_frag').textContent + shader.fragmentShader;
    shader.fragmentShader = shader.fragmentShader.replace(
        'vec4 diffuseColor = vec4( diffuse, opacity );',
        'vec3 tensionCol = getTensionColor(vStretch);\\nvec4 diffuseColor = vec4( tensionCol, opacity );'
    );
};
var sheetMesh = new THREE.Mesh(sheetGeo, sheetMat);
scene.add(sheetMesh);

// ── MODE B: GPGPU RADIAL SPRING PHYSICS ──────────────────────────────────────
var WIDTH = 128, HEIGHT = 128;
var gpuCompute, posVariable, velVariable, gpgpuMat, gpgpuMesh;

if(typeof THREE.GPUComputationRenderer !== 'undefined') {
    gpuCompute = new THREE.GPUComputationRenderer(WIDTH, HEIGHT, renderer);
    var dtPosition = gpuCompute.createTexture();
    var dtVelocity = gpuCompute.createTexture();
    var pArray = dtPosition.image.data;
    var vArray = dtVelocity.image.data;

    for(var j = 0; j < HEIGHT; j++) {
        for(var i = 0; i < WIDTH; i++) {
            var idx   = (j * WIDTH + i) * 4;
            var u     = i / (WIDTH  - 1);
            var v     = j / (HEIGHT - 1);
            var phi   = v * Math.PI;
            var theta = u * Math.PI * 2;
            pArray[idx]     = BASE_R;
            pArray[idx + 1] = Math.sin(phi) * Math.cos(theta);
            pArray[idx + 2] = Math.cos(phi);
            pArray[idx + 3] = Math.sin(phi) * Math.sin(theta);
            vArray[idx] = vArray[idx+1] = vArray[idx+2] = vArray[idx+3] = 0;
        }
    }

    velVariable = gpuCompute.addVariable('textureVelocity', document.getElementById('shaderB_vel').textContent, dtVelocity);
    posVariable = gpuCompute.addVariable('texturePosition', document.getElementById('shaderB_pos').textContent, dtPosition);
    gpuCompute.setVariableDependencies(velVariable, [posVariable, velVariable]);
    gpuCompute.setVariableDependencies(posVariable, [posVariable, velVariable]);
    velVariable.material.uniforms = sharedUniforms;
    posVariable.material.uniforms = sharedUniforms;
    gpuCompute.init();

    var gpgpuGeo = new THREE.PlaneGeometry(BASE_R * 2, BASE_R * 2, WIDTH - 1, HEIGHT - 1);
    gpgpuMat = new THREE.MeshPhongMaterial({
        side: THREE.DoubleSide, transparent: true, opacity: 0.95,
        shininess: 90, specular: new THREE.Color(0x4466cc)
    });
    gpgpuMat.onBeforeCompile = function(shader) {
        shader.uniforms.texturePosition = { value: null };
        shader.uniforms.u_baseR         = sharedUniforms.u_baseR;
        shader.uniforms.u_globalMax     = sharedUniforms.u_globalMax;
        gpgpuMat.userData.shader        = shader;

        shader.vertexShader = 'uniform sampler2D texturePosition;\\nuniform float u_baseR;\\nuniform float u_globalMax;\\nvarying float vStretch;\\n' + shader.vertexShader;
        shader.vertexShader = shader.vertexShader.replace(
            '#include <begin_vertex>',
            document.getElementById('shaderB_vert').textContent
        );
        shader.fragmentShader = 'varying float vStretch;\\n' + document.getElementById('shader_heatmap_frag').textContent + shader.fragmentShader;
        shader.fragmentShader = shader.fragmentShader.replace(
            'vec4 diffuseColor = vec4( diffuse, opacity );',
            'vec3 tensionCol = getTensionColor(vStretch);\\nvec4 diffuseColor = vec4( tensionCol, opacity );'
        );
    };
    gpgpuMesh = new THREE.Mesh(gpgpuGeo, gpgpuMat);
    gpgpuMesh.visible = false;
    scene.add(gpgpuMesh);
}

// ── Animation loop ────────────────────────────────────────────────────────────
var clock = new THREE.Clock();
var currentRotation = new THREE.Quaternion();

function animate() {
    requestAnimationFrame(animate);
    var dt = Math.min(clock.getDelta(), 0.05);

    // Envelope: attack/release for all 88 keys
    for(var i = 0; i < N_KEYS; i++) {
        var tgt = keyHeld[i] ? 1 : 0;
        radLens[i] += (tgt - radLens[i]) * Math.min(1, dt * 5.5);
    }
    window._radLens = radLens.slice();

    // Summed rotation from all active keys
    var rotAxis = new THREE.Vector3(0, 0, 0);
    for(var i = 0; i < N_KEYS; i++) {
        if(radLens[i] > 0.005) {
            rotAxis.add(DIRS[i].clone().multiplyScalar(radLens[i] * rotForces[i]));
        }
    }

    if(rotAxis.lengthSq() > 0.0001) {
        var speed = rotAxis.length();
        rotAxis.normalize();
        currentRotation.premultiply(new THREE.Quaternion().setFromAxisAngle(rotAxis, speed * dt * 0.5));
    } else {
        currentRotation.premultiply(new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(0,1,0), 0.1 * dt));
    }

    solidSphere.quaternion.copy(currentRotation);
    sheetMesh.quaternion.copy(currentRotation);
    if(gpgpuMesh) gpgpuMesh.quaternion.copy(currentRotation);

    // Modes A and B only
    sharedUniforms.u_baseR.value = BASE_R;
    solidSphere.visible = (mode === 0);

    if(mode === 0) {
        sheetMesh.visible = true;
        if(gpgpuMesh) gpgpuMesh.visible = false;
    } else {
        sheetMesh.visible = false;
        if(gpuCompute && gpgpuMesh) {
            gpgpuMesh.visible = true;
            gpuCompute.compute();
            if(gpgpuMat.userData.shader)
                gpgpuMat.userData.shader.uniforms.texturePosition.value = gpuCompute.getCurrentRenderTarget(posVariable).texture;
        }
    }

    renderer.render(scene, camera);
}

// ── API ───────────────────────────────────────────────────────────────────────
function setKey(i, v) { if(i >= 0 && i < N_KEYS) keyHeld[i] = v; }
function setMode(m) {
    mode = m;
    document.getElementById('lbl').textContent = m === 0 ? 'MODE A — GPU EXACT TAUT' : 'MODE B — GPGPU PHYSICS BOUNCE';
}
function updateSettings(gMax) {
    globalMax = gMax;
    sharedUniforms.u_globalMax.value = gMax;
}

window.addEventListener('resize', function() {
    camera.aspect = innerWidth / innerHeight;
    camera.updateProjectionMatrix();
    renderer.setSize(innerWidth, innerHeight);
});

animate();
<\/script></body></html>`
    }

    // ── Settings panel ───────────────────────────────────────────────────
    Rectangle {
        id: settingsPanel
        width: 220
        anchors.top: parent.top
        anchors.bottom: modeToggle.top
        anchors.right: parent.right
        anchors.bottomMargin: 8
        color: "#0a0c1c"
        border.color: "#181f42"; border.width: 1
        visible: root.showSettings

        Column {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 12

            Text { text: "GLOBAL MAX LENGTH"; color: "#99bbff"; font.pixelSize: 11; font.family: "Courier New"; font.letterSpacing: 1 }
            Slider {
                width: parent.width
                from: 0.5; to: 4.0; value: root.globalMaxLength
                onValueChanged: { root.globalMaxLength = value; root.sendSettingsToWeb() }
            }
            Text {
                text: root.globalMaxLength.toFixed(2)
                color: "#4466aa"; font.pixelSize: 10; font.family: "Courier New"
                anchors.horizontalCenter: parent.horizontalCenter
            }
        }
    }

    // ── Settings toggle ──────────────────────────────────────────────────
    Rectangle {
        anchors.bottom: parent.bottom
        anchors.right: modeToggle.left
        anchors.margins: 10
        width: 100; height: 28; radius: 5
        color: root.showSettings ? "#1a224a" : "#0a0c1c"
        border.color: "#181f42"; border.width: 1
        Text {
            anchors.centerIn: parent; text: "SETTINGS"
            font.pixelSize: 10; font.family: "Courier New"; font.letterSpacing: 1.5; color: "#3355aa"
        }
        MouseArea { anchors.fill: parent; onClicked: root.showSettings = !root.showSettings }
    }

    // ── Mode toggle ──────────────────────────────────────────────────────
    Rectangle {
        id: modeToggle
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.margins: 10
        width: 230; height: 28; radius: 5
        color: "#0a0c1c"; border.color: "#181f42"; border.width: 1
        Text {
            anchors.centerIn: parent
            text: root.activeMode === 0 ? "MODE A · GPU EXACT TAUT" : "MODE B · GPGPU PHYSICS"
            font.pixelSize: 10; font.family: "Courier New"; font.letterSpacing: 1.5; color: "#3355aa"
        }
        MouseArea {
            anchors.fill: parent
            onClicked: {
                root.activeMode = (root.activeMode + 1) % 2
                if (root.pageReady) view.runJavaScript("setMode(" + root.activeMode + ")")
            }
        }
    }
}
