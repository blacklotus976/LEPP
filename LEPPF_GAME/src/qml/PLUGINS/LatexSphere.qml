import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtWebEngine 6.5
import "../PLUGIN_INTERFACES"

// ─────────────────────────────────────────────────────────────────────────────
//  Latex Sphere  (plugin port of temp.qml — Latex Sphere 40-Key Engine)
//  Visuals / shaders / physics are 1-to-1 identical to the original.
//  Input change only: keyboard keys → piano note events via Plugin2DInterface.
//  Piano keyIndex 0-87 maps to one of 40 Fibonacci-sphere needles via % 40.
// ─────────────────────────────────────────────────────────────────────────────

Plugin2DInterface {
    id: root
    pluginName: "Latex Sphere"
    bgColor: "#06060f"

    property bool pageReady: false

    property var  keyMults:       new Array(40).fill(1.0)
    property var  keyForces:      new Array(40).fill(1.0)
    property real globalMaxLength: 1.5
    property real latexBaseRadius: 1.8
    property bool showSettings:   false
    property real spreadRadius:   0.85

    // kept for the per-key labels in the settings list
    readonly property string keyChars: "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"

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

    function sendToWeb() {
        if (!pageReady) return
        view.runJavaScript(
            "updateSettings(" + globalMaxLength + "," + latexBaseRadius + "," +
            JSON.stringify(keyMults) + "," + JSON.stringify(keyForces) + "," + spreadRadius + ")"
        )
    }

    function onNoteEvent(note, isPressed) {
        if (!pageReady) return
        var info = noteToInfo(note)
        if (!info) return
        var slot = info.keyIndex % 40
        view.runJavaScript("setKey(" + slot + ", " + (isPressed ? "true" : "false") + ")")
    }

    // ── WebEngine view ───────────────────────────────────────────────────────
    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "#06060f"
        settings.javascriptEnabled: true
        Component.onCompleted: loadHtml(htmlContent)
        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus)
                root.pageReady = true
        }

        // ── HTML payload — identical to temp.qml ────────────────────────────
        property string htmlContent: `<!DOCTYPE html>
<html><head>
<style>
  body { margin:0; background:#06060f; overflow:hidden; width:100vw; height:100vh; }
  canvas { position:fixed; top:0; left:0; }
  #lbl { position:fixed; top:20px; left:20px; font:10px monospace; color:#4488ff; letter-spacing:2px; pointer-events:none; }
</style>

<script id="vs" type="x-shader/x-vertex">
  uniform float u_radLens[40];
  uniform float u_mults[40];
  uniform vec3  u_dirs[40];
  uniform float u_globalMax;
  uniform float u_baseR;
  uniform float u_spread;

  varying float vStretch;
  varying vec3  vNormal;
  varying vec3  vViewPos;

  void main() {
    vec3 n = normalize(position);

    float totalDisplace = 0.0;

    for (int i = 0; i < 40; i++) {
      float needleReach = 1.8 + (u_globalMax * u_radLens[i] * u_mults[i]);
      float pullAmount  = max(0.0, needleReach - u_baseR);

      float cosA  = clamp(dot(n, u_dirs[i]), -1.0, 1.0);
      float angle = acos(cosA);
      float t = 1.0 - angle / 3.14159265;
      float k = 4.0 / u_spread;
      float influence = pow(max(0.0, t), k);

      totalDisplace += pullAmount * influence;
    }

    float cap = u_globalMax * 3.0;
    float displacement = cap * tanh(totalDisplace / cap);

    float r = u_baseR + displacement;

    vStretch  = clamp(displacement / u_globalMax, 0.0, 1.0);
    vNormal   = n;
    vec4 mvPos = modelViewMatrix * vec4(n * r, 1.0);
    vViewPos   = -mvPos.xyz;
    gl_Position = projectionMatrix * mvPos;
  }
<\/script>

<script id="fs" type="x-shader/x-fragment">
  varying float vStretch;
  varying vec3  vNormal;
  varying vec3  vViewPos;

  vec3 getCol(float t) {
    if (t < 0.3) return mix(vec3(0.02, 0.05, 0.2), vec3(0.0, 0.5, 1.0), t / 0.3);
    if (t < 0.7) return mix(vec3(0.0, 0.5, 1.0), vec3(1.0, 0.8, 0.0), (t - 0.3) / 0.4);
    return mix(vec3(1.0, 0.8, 0.0), vec3(1.0, 0.0, 0.0), (t - 0.7) / 0.3);
  }

  void main() {
    vec3 N    = normalize(vNormal);
    vec3 V    = normalize(vViewPos);
    vec3 L    = normalize(vec3(5.0, 10.0, 8.0));
    float diff = max(dot(N, L), 0.0);
    vec3 H    = normalize(L + V);
    float spec = pow(max(dot(N, H), 0.0), 32.0);
    float rim  = pow(1.0 - max(dot(N, V), 0.0), 4.0);
    vec3 col   = getCol(vStretch);
    gl_FragColor = vec4(col * (diff + 0.2) + vec3(0.5) * spec + col * rim * 0.5, 0.95);
  }
<\/script>

</head><body>
<div id="lbl">40-KEY REALISTIC LATEX ENGINE</div>
<script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"><\/script>
<script>
let radLens   = new Array(40).fill(0);
let keyHeld   = new Array(40).fill(false);
let mults     = new Array(40).fill(1.0);
let forces    = new Array(40).fill(1.0);
let baseR     = 1.8;
let globalMax = 1.5;

const DIRS = (function () {
  const phi = Math.PI * (3 - Math.sqrt(5)), a = [];
  for (let i = 0; i < 40; i++) {
    let y = 1 - (i / 39) * 2;
    let r = Math.sqrt(Math.max(0, 1 - y * y));
    let t = phi * i;
    a.push(new THREE.Vector3(Math.cos(t) * r, y, Math.sin(t) * r).normalize());
  }
  return a;
})();

const renderer = new THREE.WebGLRenderer({ antialias: true });
renderer.setSize(window.innerWidth, window.innerHeight);
document.body.appendChild(renderer.domElement);
renderer.domElement.style.cssText = 'position:fixed;top:0;left:0;';

const scene  = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(40, window.innerWidth / window.innerHeight, 0.1, 100);
camera.position.z = 8;

const mat = new THREE.ShaderMaterial({
  uniforms: {
    u_radLens:   { value: radLens   },
    u_mults:     { value: mults     },
    u_dirs:      { value: DIRS      },
    u_baseR:     { value: baseR     },
    u_globalMax: { value: globalMax },
    u_spread:    { value: 0.85      }
  },
  vertexShader:   document.getElementById('vs').textContent,
  fragmentShader: document.getElementById('fs').textContent,
  side: THREE.DoubleSide,
  transparent: true
});

const mesh = new THREE.Mesh(new THREE.SphereGeometry(1, 160, 80), mat);
scene.add(mesh);

let worldRot   = new THREE.Quaternion();
let currentVel = new THREE.Vector3(0, 0, 0);
let ambientRot = 0.001;

function animate() {
  requestAnimationFrame(animate);

  for (let i = 0; i < 40; i++)
    radLens[i] += ((keyHeld[i] ? 1 : 0) - radLens[i]) * 0.05;

  let targetVel    = new THREE.Vector3(0, 0, 0);
  let activeNeedles = 0;

  for (let i = 0; i < 40; i++) {
    if (radLens[i] > 0.01) {
      targetVel.add(DIRS[i].clone().multiplyScalar(radLens[i] * forces[i] * 0.008));
      activeNeedles++;
    }
  }

  let lerpFactor = activeNeedles > 0 ? 0.01 : 0.005;
  currentVel.lerp(targetVel, lerpFactor);
  currentVel.multiplyScalar(0.995);

  if (currentVel.lengthSq() > 0.0000001) {
    let speed = currentVel.length();
    let axis  = currentVel.clone().normalize();
    worldRot.premultiply(new THREE.Quaternion().setFromAxisAngle(axis, speed));
  } else {
    worldRot.premultiply(new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(0, 1, 0), ambientRot));
  }

  mesh.quaternion.copy(worldRot);
  renderer.render(scene, camera);
}

window.setKey = function(i, v) { keyHeld[i] = v; };

window.updateSettings = function(g, b, m, f, sp) {
  globalMax = g;
  baseR     = b;
  mat.uniforms.u_globalMax.value = g;
  mat.uniforms.u_baseR.value     = b;
  mat.uniforms.u_spread.value    = sp;
  for (let i = 0; i < 40; i++) { mults[i] = m[i]; forces[i] = f[i]; }
};

animate();

window.onresize = function() {
  renderer.setSize(window.innerWidth, window.innerHeight);
  camera.aspect = window.innerWidth / window.innerHeight;
  camera.updateProjectionMatrix();
};
<\/script></body></html>`
    }

    // ── Settings panel overlay ───────────────────────────────────────────
    Rectangle {
        id: settingsPanel
        width: 350
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        color: "#0a0c1c"
        visible: root.showSettings
        border.color: "#1a2540"

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 10

            Text { text: "GLOBAL CONTROLS"; color: "white"; font.bold: true }

            Text { text: "Base Radius"; color: "#aaaacc"; font.pixelSize: 11 }
            Slider {
                id: baseS
                from: 0.1; to: 1.8; value: root.latexBaseRadius
                Layout.fillWidth: true
                onMoved: { root.latexBaseRadius = value; root.sendToWeb() }
            }

            Text { text: "Spike Sharpness ↔ Bridge Blend"; color: "#aaaacc"; font.pixelSize: 11 }
            Slider {
                from: 0.2; to: 1.8; value: root.spreadRadius
                Layout.fillWidth: true
                onMoved: { root.spreadRadius = value; root.sendToWeb() }
            }

            Text { text: "PER-KEY CONFIG"; color: "white" }
            Text { text: "  mult (height) / force (spin)"; color: "#aaaacc"; font.pixelSize: 10 }

            ListView {
                Layout.fillHeight: true
                Layout.fillWidth: true
                clip: true
                model: 40
                delegate: Row {
                    spacing: 5
                    Text { text: root.keyChars[index]; color: "#4488ff"; width: 20; font.pixelSize: 11 }
                    Slider {
                        width: 100; from: 0.1; to: 5.0; value: root.keyMults[index]
                        onMoved: { root.keyMults[index] = value; root.sendToWeb() }
                    }
                    Slider {
                        width: 100; from: 0.1; to: 5.0; value: root.keyForces[index]
                        onMoved: { root.keyForces[index] = value; root.sendToWeb() }
                    }
                }
            }
        }
    }

    Button {
        text: "SETTINGS"
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.margins: 10
        onClicked: root.showSettings = !root.showSettings
    }
}
