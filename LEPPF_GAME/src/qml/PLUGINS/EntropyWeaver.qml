import QtQuick 6.5
import QtQuick.Controls 6.5
import QtWebEngine 6.5
import "../PLUGIN_INTERFACES"

// ─────────────────────────────────────────────────────────────────────────────
//  Entropy Weaver  (plugin port of temp.qml)
//  Visuals / shaders / GPU physics are 1-to-1 identical to the original.
//  Input change only: keyboard keys → piano note events via Plugin2DInterface.
//  Piano keyIndex 0-87 maps to one of 40 Fibonacci-sphere wells via % 40.
// ─────────────────────────────────────────────────────────────────────────────

Plugin2DInterface {
    id: root
    pluginName: "Entropy Weaver"
    bgColor: "#010103"

    property bool pageReady: false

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

    function onNoteEvent(note, isPressed) {
        if (!pageReady) return
        var info = noteToInfo(note)
        if (!info) return
        // Map 88 piano keys → 40 Fibonacci wells (same index space as original keyboard)
        var slot = info.keyIndex % 40
        view.runJavaScript("setKey(" + slot + ", " + (isPressed ? "true" : "false") + ")")
    }

    // ── WebEngine view ───────────────────────────────────────────────────────
    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "#010103"
        settings.javascriptEnabled: true
        Component.onCompleted: loadHtml(htmlContent)
        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus)
                root.pageReady = true
        }

        // ── HTML payload — identical to temp.qml ────────────────────────────
        property string htmlContent: `<!DOCTYPE html>
<html><head>
<style> body{margin:0;background:#010103;overflow:hidden;width:100vw;height:100vh;} </style>
<script id="vs" type="x-shader/x-vertex">
  uniform sampler2D u_posTex;
  uniform sampler2D u_velTex;
  varying float vVel;
  varying float vDist;

  void main() {
    vec4 posData = texture2D(u_posTex, uv);
    vec4 velData = texture2D(u_velTex, uv);
    vVel = length(velData.xyz);
    vDist = length(posData.xyz);

    vec4 mvPos = modelViewMatrix * vec4(posData.xyz, 1.0);

    gl_PointSize = (1.2 / -mvPos.z) * (1.0 + vVel * 10.0);
    gl_Position = projectionMatrix * mvPos;
  }
<\/script>
<script id="fs" type="x-shader/x-fragment">
  varying float vVel;
  varying float vDist;
  void main() {
    float r = distance(gl_PointCoord, vec2(0.5));
    if(r > 0.5) discard;

    vec3 cold = vec3(0.1, 0.05, 0.4);
    vec3 mid  = vec3(0.0, 0.7,  1.0);
    vec3 hot  = vec3(1.0, 1.0,  1.0);

    vec3 col = mix(cold, mid, clamp(vVel * 8.0, 0.0, 1.0));
    col = mix(col, hot, clamp(vVel * 25.0 - 0.8, 0.0, 1.0));
    col = mix(col, vec3(0.2, 0.1, 0.4), clamp(vDist * 0.1 - 0.5, 0.0, 1.0));

    gl_FragColor = vec4(col, (0.5 - r) * 0.4);
  }
<\/script>
</head><body>
<script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"><\/script>
<script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/misc/GPUComputationRenderer.js"><\/script>
<script>
const size = 1024;
const renderer = new THREE.WebGLRenderer({antialias:false, powerPreference:"high-performance"});
renderer.setSize(window.innerWidth, window.innerHeight);
document.body.appendChild(renderer.domElement);
renderer.domElement.style.cssText = 'position:fixed;top:0;left:0;';

const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(45, window.innerWidth/window.innerHeight, 0.1, 1000);
camera.position.z = 18;

const gpu = new THREE.GPUComputationRenderer(size, size, renderer);
const dtPos = gpu.createTexture();
const pData = dtPos.image.data;
for(let i=0; i<pData.length; i+=4){
  let r = 5.0 + Math.random() * 2.5;
  let phi = Math.acos(1 - 2*Math.random()), theta = 2*Math.PI*Math.random();
  pData[i]   = r*Math.sin(phi)*Math.cos(theta);
  pData[i+1] = r*Math.cos(phi);
  pData[i+2] = r*Math.sin(phi)*Math.sin(theta);
  pData[i+3] = 1.0;
}

const velVar = gpu.addVariable("textureVelocity", \`
  uniform vec3  u_dirs[40];
  uniform float u_keys[40];
  void main() {
    vec2 uv = gl_FragCoord.xy / resolution.xy;
    vec3 p  = texture2D(texturePosition,  uv).xyz;
    vec3 v  = texture2D(textureVelocity,  uv).xyz;

    vec3 force = -normalize(p) * 0.0008;

    for(int i=0; i<40; i++) {
        if(u_keys[i] > 0.01) {
            vec3  sPos = u_dirs[i] * 7.5;
            vec3  dir  = sPos - p;
            float d2   = dot(dir, dir);
            force += (dir / d2) * 0.018;
        }
    }

    gl_FragColor = vec4((v + force) * 0.97, 1.0);
  }
\`, gpu.createTexture());

const posVar = gpu.addVariable("texturePosition",
  "void main() { vec2 uv = gl_FragCoord.xy/resolution.xy; vec3 p = texture2D(texturePosition, uv).xyz; vec3 v = texture2D(textureVelocity, uv).xyz; gl_FragColor = vec4(p + v, 1.0); }",
  dtPos);

gpu.setVariableDependencies(velVar, [posVar, velVar]);
gpu.setVariableDependencies(posVar, [posVar, velVar]);

let keyVals = new Array(40).fill(0);

velVar.material.uniforms.u_dirs = { value: (function(){
  let phi = Math.PI*(3-Math.sqrt(5)), a=[];
  for(let i=0; i<40; i++){
    let y = 1 - (i/39)*2, r = Math.sqrt(Math.max(0, 1-y*y)), t = phi*i;
    a.push(new THREE.Vector3(Math.cos(t)*r, y, Math.sin(t)*r));
  }
  return a;
})() };
velVar.material.uniforms.u_keys = { value: keyVals };
gpu.init();

const geo = new THREE.BufferGeometry();
const uvs = new Float32Array(size * size * 2);
for(let i=0; i<size*size; i++){ uvs[i*2]=(i%size)/size; uvs[i*2+1]=Math.floor(i/size)/size; }
geo.setAttribute('position', new THREE.BufferAttribute(new Float32Array(size*size*3), 3));
geo.setAttribute('uv',       new THREE.BufferAttribute(uvs, 2));

const mat = new THREE.ShaderMaterial({
  uniforms: { u_posTex: {value:null}, u_velTex: {value:null} },
  vertexShader:   document.getElementById('vs').textContent,
  fragmentShader: document.getElementById('fs').textContent,
  transparent: true,
  blending: THREE.AdditiveBlending,
  depthWrite: false
});
scene.add(new THREE.Points(geo, mat));

function animate() {
  requestAnimationFrame(animate);
  gpu.compute();
  mat.uniforms.u_posTex.value = gpu.getCurrentRenderTarget(posVar).texture;
  mat.uniforms.u_velTex.value = gpu.getCurrentRenderTarget(velVar).texture;

  let t = Date.now() * 0.00015;
  camera.position.set(Math.sin(t)*20, Math.cos(t*0.5)*5, Math.cos(t)*20);
  camera.lookAt(0,0,0);

  renderer.render(scene, camera);
}

// ── API called by QML onNoteEvent ─────────────────────────────────────────
window.setKey = function(i, v) { keyVals[i] = v ? 1.0 : 0.0; };

animate();

window.onresize = function() {
  renderer.setSize(window.innerWidth, window.innerHeight);
  camera.aspect = window.innerWidth / window.innerHeight;
  camera.updateProjectionMatrix();
};
<\/script></body></html>`
    }
}
