// import QtQuick 2.15
// import QtQuick.Window 2.15
// import QtQuick.Controls 2.15
// import QtWebEngine 1.10
//
// Window {
//     id: root
//     visible: true
//     width: 1100
//     height: 800
//     title: "Gemini Archive: The Entropy Weaver"
//     color: "#010103"
//
//     property var keyHeld: new Array(40).fill(false)
//     readonly property string keyChars: "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
//
//     Item {
//         anchors.fill: parent
//         focus: true
//         Keys.onPressed: function(ev) {
//             var idx = keyChars.indexOf(ev.text.toUpperCase());
//             if (idx !== -1) webview.runJavaScript(`setKey(${idx}, true)`);
//         }
//         Keys.onReleased: function(ev) {
//             var idx = keyChars.indexOf(ev.text.toUpperCase());
//             if (idx !== -1) webview.runJavaScript(`setKey(${idx}, false)`);
//         }
//
//         WebEngineView {
//             id: webview
//             anchors.fill: parent
//             backgroundColor: "#010103"
//             settings.javascriptEnabled: true
//             Component.onCompleted: loadHtml(htmlContent)
//
//             property string htmlContent: `<!DOCTYPE html>
// <html><head>
// <style> body { margin:0; background:#010103; overflow:hidden; } </style>
// <script id="vs" type="x-shader/x-vertex">
//   uniform sampler2D u_posTex;
//   uniform sampler2D u_velTex;
//   varying float vVel;
//   varying float vDist;
//
//   void main() {
//     vec4 posData = texture2D(u_posTex, uv);
//     vec4 velData = texture2D(u_velTex, uv);
//     vVel = length(velData.xyz);
//     vDist = length(posData.xyz);
//
//     vec4 mvPos = modelViewMatrix * vec4(posData.xyz, 1.0);
//
//     // Tiny, sharp points for a true "dust" look
//     // gl_PointSize = (2.8 / -mvPos.z) * (1.0 + vVel * 15.0);
//     gl_PointSize = (1.2 / -mvPos.z) * (1.0 + vVel * 10.0); // Smaller, sharper grains
//     gl_Position = projectionMatrix * mvPos;
//   }
// </script>
// <script id="fs" type="x-shader/x-fragment">
//   varying float vVel;
//   varying float vDist;
//   void main() {
//     float r = distance(gl_PointCoord, vec2(0.5));
//     if(r > 0.5) discard;
//
//     // Gemini Color Palette: Deep Space to Incandescent Core
//     vec3 cold = vec3(0.1, 0.05, 0.4);   // Midnight Blue
//     vec3 mid  = vec3(0.0, 0.7, 1.0);   // Electric Cyan
//     vec3 hot  = vec3(1.0, 1.0, 1.0);   // Incandescent White
//
//     vec3 col = mix(cold, mid, clamp(vVel * 8.0, 0.0, 1.0));
//     col = mix(col, hot, clamp(vVel * 25.0 - 0.8, 0.0, 1.0));
//
//     // Add a slight purplish tint to the distant "resting" dust
//     col = mix(col, vec3(0.2, 0.1, 0.4), clamp(vDist * 0.1 - 0.5, 0.0, 1.0));
//
//     // gl_FragColor = vec4(col, (0.5 - r) * 1.5);
//     gl_FragColor = vec4(col, (0.5 - r) * 0.4); // Lower opacity so 1M points don't oversaturate
// }
// </script>
// </head><body>
// <script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"></script>
// <script src="https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/misc/GPUComputationRenderer.js"></script>
// <script>
// const size = 1024;
// const renderer = new THREE.WebGLRenderer({antialias:false, powerPreference:"high-performance"});
// renderer.setSize(window.innerWidth, window.innerHeight);
// document.body.appendChild(renderer.domElement);
//
// const scene = new THREE.Scene();
// const camera = new THREE.PerspectiveCamera(45, window.innerWidth/window.innerHeight, 0.1, 1000);
// camera.position.z = 18;
//
// const gpu = new THREE.GPUComputationRenderer(size, size, renderer);
// const dtPos = gpu.createTexture();
// const pData = dtPos.image.data;
// for(let i=0; i<pData.length; i+=4){
//   let r = 5.0 + Math.random() * 2.5;
//   let phi = Math.acos(1 - 2*Math.random()), theta = 2*Math.PI*Math.random();
//   pData[i] = r*Math.sin(phi)*Math.cos(theta);
//   pData[i+1] = r*Math.cos(phi);
//   pData[i+2] = r*Math.sin(phi)*Math.sin(theta);
//   pData[i+3] = 1.0;
// }
//
// const velVar = gpu.addVariable("textureVelocity", \`
//   uniform vec3 u_dirs[40]; uniform float u_keys[40];
//   void main() {
//     vec2 uv = gl_FragCoord.xy / resolution.xy;
//     vec3 p = texture2D(texturePosition, uv).xyz;
//     vec3 v = texture2D(textureVelocity, uv).xyz;
//
//     // 1. Gentle attraction to center (Entropy barrier)
//     vec3 force = -normalize(p) * 0.0008;
//
//     // 2. Harmonic Singularities (Note Wells)
//     for(int i=0; i<40; i++) {
//         if(u_keys[i] > 0.01) {
//             vec3 sPos = u_dirs[i] * 7.5;
//             vec3 dir = sPos - p;
//             float d2 = dot(dir, dir);
//             // Pure inverse square law for realistic gravity bridges
//             force += (dir / d2) * 0.018;
//         }
//     }
//
//     // 3. High-quality friction (prevents chaotic jitter)
//     gl_FragColor = vec4((v + force) * 0.97, 1.0);
//   }
// \`, gpu.createTexture());
//
// const posVar = gpu.addVariable("texturePosition", "void main() { vec2 uv = gl_FragCoord.xy/resolution.xy; vec3 p = texture2D(texturePosition, uv).xyz; vec3 v = texture2D(textureVelocity, uv).xyz; gl_FragColor = vec4(p + v, 1.0); }", dtPos);
//
// gpu.setVariableDependencies(velVar, [posVar, velVar]);
// gpu.setVariableDependencies(posVar, [posVar, velVar]);
// let keyVals = new Array(40).fill(0);
// velVar.material.uniforms.u_dirs = { value: (function(){
//   let phi = Math.PI*(3-Math.sqrt(5)), a=[];
//   for(let i=0; i<40; i++){
//     let y = 1 - (i/39)*2, r = Math.sqrt(Math.max(0, 1-y*y)), t = phi*i;
//     a.push(new THREE.Vector3(Math.cos(t)*r, y, Math.sin(t)*r));
//   }
//   return a;
// })() };
// velVar.material.uniforms.u_keys = { value: keyVals };
// gpu.init();
//
// const geo = new THREE.BufferGeometry();
// const uvs = new Float32Array(size * size * 2);
// for(let i=0; i<size*size; i++){ uvs[i*2]=(i%size)/size; uvs[i*2+1]=Math.floor(i/size)/size; }
// geo.setAttribute('position', new THREE.BufferAttribute(new Float32Array(size*size*3), 3));
// geo.setAttribute('uv', new THREE.BufferAttribute(uvs, 2));
//
// const mat = new THREE.ShaderMaterial({
//   uniforms: { u_posTex: {value:null}, u_velTex: {value:null} },
//   vertexShader: document.getElementById('vs').textContent,
//   fragmentShader: document.getElementById('fs').textContent,
//   transparent: true, blending: THREE.AdditiveBlending, depthWrite: false
// });
// scene.add(new THREE.Points(geo, mat));
//
// function animate() {
//   requestAnimationFrame(animate);
//   gpu.compute();
//   mat.uniforms.u_posTex.value = gpu.getCurrentRenderTarget(posVar).texture;
//   mat.uniforms.u_velTex.value = gpu.getCurrentRenderTarget(velVar).texture;
//
//   // Slow, cinematic orbit
//   let t = Date.now() * 0.00015;
//   camera.position.set(Math.sin(t)*20, Math.cos(t*0.5)*5, Math.cos(t)*20);
//   camera.lookAt(0,0,0);
//
//   renderer.render(scene, camera);
// }
// window.setKey = (i,v) => { keyVals[i] = v ? 1.0 : 0.0; };
// animate();
// window.onresize = () => { renderer.setSize(window.innerWidth, window.innerHeight); camera.aspect = window.innerWidth/window.innerHeight; camera.updateProjectionMatrix(); };
// </script></body></html>`
//         }
//     }
// }


//
// import QtQuick 2.15
// import QtQuick.Window 2.15
// import QtQuick.Controls 2.15
// import QtWebEngine 1.10
// import QtQuick.Layouts 6.5
//
// Window {
//     id: root
//     visible: true
//     width: 1100
//     height: 800
//     title: "Latex Sphere 40-Key Engine"
//     color: "#06060f"
//
//     property var keyHeld: new Array(40).fill(false)
//     property var keyMults: new Array(40).fill(1.0)
//     property var keyForces: new Array(40).fill(1.0)
//     property real globalMaxLength: 1.5
//     property real latexBaseRadius: 1.8
//     property bool webReady: false
//     property bool showSettings: false
//     property real spreadRadius: 0.85   // maps to sharpness k = 4.0/spreadRadius
//
//     readonly property string keyChars: "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"
//
//     function sendToWeb() {
//         if (!webReady) return;
//         webview.runJavaScript(`updateSettings(${globalMaxLength}, ${latexBaseRadius}, ${JSON.stringify(keyMults)}, ${JSON.stringify(keyForces)}, ${spreadRadius})`);
//     }
//
//     Item {
//         anchors.fill: parent
//         focus: true
//         Keys.onPressed: function(ev) {
//             if (ev.isAutoRepeat) return;
//             var idx = keyChars.indexOf(ev.text.toUpperCase());
//             if (idx !== -1) {
//                 keyHeld[idx] = true;
//                 webview.runJavaScript(`setKey(${idx}, true)`);
//             }
//         }
//         Keys.onReleased: function(ev) {
//             var idx = keyChars.indexOf(ev.text.toUpperCase());
//             if (idx !== -1) {
//                 keyHeld[idx] = false;
//                 webview.runJavaScript(`setKey(${idx}, false)`);
//             }
//         }
//
//         WebEngineView {
//             id: webview
//             anchors.fill: parent
//             backgroundColor: "#06060f"
//             settings.javascriptEnabled: true
//             Component.onCompleted: loadHtml(htmlContent)
//
//             property string htmlContent: `<!DOCTYPE html>
// <html><head>
// <style>
//   body { margin:0; background:#06060f; overflow:hidden; }
//   #lbl { position:absolute; top:20px; left:20px; font:10px monospace; color:#4488ff; letter-spacing:2px; pointer-events:none; }
// </style>
//
// <script id="vs" type="x-shader/x-vertex">
//   uniform float u_radLens[40];
//   uniform float u_mults[40];
//   uniform vec3  u_dirs[40];
//   uniform float u_globalMax;
//   uniform float u_baseR;     // Initial sphere radius
//   uniform float u_spread;
//
//   varying float vStretch;
//   varying vec3  vNormal;
//   varying vec3  vViewPos;
//
//   void main() {
//     vec3 n = normalize(position);
//
//     // Initial state: The "rest" length of a needle is 1.8.
//     // If u_baseR is 1.8, it's a perfect sphere.
//     // If u_baseR is 0.5, the surface must stretch to reach the 1.8 needle tips.
//     float totalDisplace = 0.0;
//
//     for (int i = 0; i < 40; i++) {
//       // Resting extension is 1.8. Active extension is 1.8 + (globalMax * lens * mult)
//       float needleReach = 1.8 + (u_globalMax * u_radLens[i] * u_mults[i]);
//
//       // Calculate how much this needle tip is "pulling" beyond the base sphere
//       float pullAmount = max(0.0, needleReach - u_baseR);
//
//       float cosA  = clamp(dot(n, u_dirs[i]), -1.0, 1.0);
//       float angle = acos(cosA);
//       float t = 1.0 - angle / 3.14159265;
//       float k = 4.0 / u_spread;
//       float influence = pow(max(0.0, t), k);
//
//       totalDisplace += pullAmount * influence;
//     }
//
//     // Tanh prevents the latex from "exploding" volume-wise under high pressure
//     float cap = u_globalMax * 3.0;
//     float displacement = cap * tanh(totalDisplace / cap);
//
//     float r = u_baseR + displacement;
//
//     // Stretch color is relative to the "unstretched" state (where r = u_baseR)
//     vStretch  = clamp(displacement / u_globalMax, 0.0, 1.0);
//     vNormal   = n;
//     vec4 mvPos = modelViewMatrix * vec4(n * r, 1.0);
//     vViewPos   = -mvPos.xyz;
//     gl_Position = projectionMatrix * mvPos;
//   }
// </script>
//
// <script id="fs" type="x-shader/x-fragment">
//   varying float vStretch;
//   varying vec3  vNormal;
//   varying vec3  vViewPos;
//
//   vec3 getCol(float t) {
//     if (t < 0.3) return mix(vec3(0.02, 0.05, 0.2), vec3(0.0, 0.5, 1.0), t / 0.3);
//     if (t < 0.7) return mix(vec3(0.0, 0.5, 1.0), vec3(1.0, 0.8, 0.0), (t - 0.3) / 0.4);
//     return mix(vec3(1.0, 0.8, 0.0), vec3(1.0, 0.0, 0.0), (t - 0.7) / 0.3);
//   }
//
//   void main() {
//     vec3 N    = normalize(vNormal);
//     vec3 V    = normalize(vViewPos);
//     vec3 L    = normalize(vec3(5.0, 10.0, 8.0));
//     float diff = max(dot(N, L), 0.0);
//     vec3 H    = normalize(L + V);
//     float spec = pow(max(dot(N, H), 0.0), 32.0);
//     float rim  = pow(1.0 - max(dot(N, V), 0.0), 4.0);
//     vec3 col   = getCol(vStretch);
//     gl_FragColor = vec4(col * (diff + 0.2) + vec3(0.5) * spec + col * rim * 0.5, 0.95);
//   }
// </script>
//
// </head><body>
// <div id="lbl">40-KEY REALISTIC LATEX ENGINE</div>
// <script src="https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js"></script>
// <script>
// let radLens   = new Array(40).fill(0);
// let keyHeld   = new Array(40).fill(false);
// let mults     = new Array(40).fill(1.0);
// let forces    = new Array(40).fill(1.0);
// let baseR     = 1.8;
// let globalMax = 1.5;
//
// // Fibonacci sphere — 40 evenly distributed needle directions
// const DIRS = (function () {
//   const phi = Math.PI * (3 - Math.sqrt(5)), a = [];
//   for (let i = 0; i < 40; i++) {
//     let y = 1 - (i / 39) * 2;
//     let r = Math.sqrt(Math.max(0, 1 - y * y));
//     let t = phi * i;
//     a.push(new THREE.Vector3(Math.cos(t) * r, y, Math.sin(t) * r).normalize());
//   }
//   return a;
// })();
//
// const renderer = new THREE.WebGLRenderer({ antialias: true });
// renderer.setSize(window.innerWidth, window.innerHeight);
// document.body.appendChild(renderer.domElement);
//
// const scene  = new THREE.Scene();
// const camera = new THREE.PerspectiveCamera(40, window.innerWidth / window.innerHeight, 0.1, 100);
// camera.position.z = 8;
//
// const mat = new THREE.ShaderMaterial({
//   uniforms: {
//     u_radLens:  { value: radLens  },
//     u_mults:    { value: mults    },
//     u_dirs:     { value: DIRS     },
//     u_baseR:    { value: baseR    },
//     u_globalMax:{ value: globalMax },
//     u_spread:   { value: 0.85     }   // default: balanced spikes + bridging
//   },
//   vertexShader:   document.getElementById('vs').textContent,
//   fragmentShader: document.getElementById('fs').textContent,
//   side: THREE.DoubleSide,
//   transparent: true
// });
//
// const mesh = new THREE.Mesh(new THREE.SphereGeometry(1, 160, 80), mat);
// scene.add(mesh);
//
// let worldRot = new THREE.Quaternion();
// let currentVel = new THREE.Vector3(0, 0, 0);
// let ambientRot = 0.001; // Extremely slow idle drift (almost imperceptible)
//
// function animate() {
//   requestAnimationFrame(animate);
//
//   // 1. Slwo down the "Attack" of the needles (the spikes grow slower)
//   // Changed from 0.15 to 0.05 for a "creeping" growth effect
//   for (let i = 0; i < 40; i++)
//     radLens[i] += ((keyHeld[i] ? 1 : 0) - radLens[i]) * 0.05;
//
//   // 2. Calculate Target Velocity
//   let targetVel = new THREE.Vector3(0, 0, 0);
//   let activeNeedles = 0;
//
//   for (let i = 0; i < 40; i++) {
//     if (radLens[i] > 0.01) {
//       // REDUCED FORCE: Changed 0.04 to 0.008 for much slower rotation potential
//       targetVel.add(DIRS[i].clone().multiplyScalar(radLens[i] * forces[i] * 0.008));
//       activeNeedles++;
//     }
//   }
//
//   // 3. HIGH INERTIA: Smoothly interpolate current velocity
//   // Changed from 0.05 to 0.01. It now takes seconds to reach full speed.
//   let lerpFactor = activeNeedles > 0 ? 0.01 : 0.005;
//   currentVel.lerp(targetVel, lerpFactor);
//
//   // 4. LOW FRICTION: Glacial deceleration
//   // Changed from 0.98 to 0.995. The sphere will "coast" for a long time.
//   currentVel.multiplyScalar(0.995);
//
//   // 5. Apply the rotation
//   if (currentVel.lengthSq() > 0.0000001) {
//     let speed = currentVel.length();
//     let axis = currentVel.clone().normalize();
//     worldRot.premultiply(new THREE.Quaternion().setFromAxisAngle(axis, speed));
//   } else {
//     // Ambient drift (Y-axis only) - set to a tiny value
//     worldRot.premultiply(new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(0, 1, 0), ambientRot));
//   }
//
//   mesh.quaternion.copy(worldRot);
//   renderer.render(scene, camera);
// }
//
// window.setKey = (i, v) => { keyHeld[i] = v; };
//
// window.updateSettings = (g, b, m, f, sp) => {
//   globalMax = g;
//   baseR     = b;
//   mat.uniforms.u_globalMax.value = g;
//   mat.uniforms.u_baseR.value     = b;
//   mat.uniforms.u_spread.value    = sp;
//   for (let i = 0; i < 40; i++) { mults[i] = m[i]; forces[i] = f[i]; }
// };
//
// animate();
// </script>
// </body></html>`
//         }
//
//         // --- Settings Panel ---
//         Rectangle {
//             id: settingsPanel
//             width: 350
//             anchors.top: parent.top; anchors.bottom: parent.bottom; anchors.right: parent.right
//             color: "#0a0c1c"; visible: root.showSettings; border.color: "#1a2540"
//
//             ColumnLayout {
//                 anchors.fill: parent; anchors.margins: 10
//
//                 Text { text: "GLOBAL CONTROLS"; color: "white"; font.bold: true }
//
//                 Text { text: "Base Radius"; color: "#aaaacc"; font.pixelSize: 11 }
//                 Slider {
//                     id: baseS; from: 0.1; to: 1.8; value: root.latexBaseRadius
//                     Layout.fillWidth: true
//                     onMoved: { root.latexBaseRadius = value; root.sendToWeb(); }
//                 }
//
//                 // spread=0.2 → k=20, sharp spikes, no bridging
//                 // spread=0.85 → k≈4.7, balanced (default)
//                 // spread=1.8 → k≈2.2, broad hills, lots of bridging
//                 Text { text: "Spike Sharpness ↔ Bridge Blend"; color: "#aaaacc"; font.pixelSize: 11 }
//                 Slider {
//                     from: 0.2; to: 1.8; value: root.spreadRadius
//                     Layout.fillWidth: true
//                     onMoved: { root.spreadRadius = value; root.sendToWeb(); }
//                 }
//
//                 Text { text: "PER-KEY CONFIG"; color: "white" }
//                 Text { text: "  mult (height) / force (spin)"; color: "#aaaacc"; font.pixelSize: 10 }
//
//                 ListView {
//                     Layout.fillHeight: true; Layout.fillWidth: true; clip: true
//                     model: 40
//                     delegate: Row {
//                         spacing: 5
//                         Text { text: root.keyChars[index]; color: "#4488ff"; width: 20 }
//                         Slider {
//                             width: 100; from: 0.1; to: 5.0; value: root.keyMults[index]
//                             onMoved: { root.keyMults[index] = value; root.sendToWeb(); }
//                         }
//                         Slider {
//                             width: 100; from: 0.1; to: 5.0; value: root.keyForces[index]
//                             onMoved: { root.keyForces[index] = value; root.sendToWeb(); }
//                         }
//                     }
//                 }
//             }
//         }
//
//         // --- Bottom UI ---
//         Button {
//             text: "SETTINGS"
//             anchors.bottom: parent.bottom; anchors.right: parent.right; anchors.margins: 10
//             onClicked: root.showSettings = !root.showSettings
//         }
//     }
//
//     Component.onCompleted: root.webReady = true
// }


//
// import QtQuick 2.15
// import QtQuick.Window 2.15
// import QtQuick.Controls 2.15
// import QtWebEngine 1.10
//
// Window {
//     id: root
//     visible: true
//     width: 960
//     height: 720
//     title: "Musical Radius Sphere"
//     color: "#06060f"
//
//     // ── Shared QML state ──────────────────────────────────────────────────
//     property var keyHeld:    [false,false,false,false,false,false,false,false,false,false]
//     property var radLenQml:  [0,0,0,0,0,0,0,0,0,0]
//     property int activeMode: 0
//     property bool webReady: false
//     property bool showSettings: false
//
//     // Musical Settings
//     property real globalMaxLength: 1.5
//     property var keyMultipliers: [1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0]
//     property var keyRotForces:   [1.0, 1.2, 1.4, 1.6, 1.8, 2.0, 2.2, 2.4, 2.6, 2.8]
//
//     function sendSettingsToWeb() {
//         if (!webReady) return;
//         var js = "updateSettings(" + globalMaxLength + ", " +
//                  JSON.stringify(keyMultipliers) + ", " +
//                  JSON.stringify(keyRotForces) + ")";
//         webview.runJavaScript(js);
//     }
//
//     // ── Key capture on a focused Item ──────────────────────────────────────
//     Item {
//         anchors.fill: parent
//         focus: true
//
//         Keys.onPressed: function(ev) {
//             if (ev.isAutoRepeat) return
//             var idx = ev.key - Qt.Key_0
//             if (idx >= 0 && idx <= 9) {
//                 var kh = root.keyHeld.slice(); kh[idx] = true; root.keyHeld = kh
//                 if (root.webReady) webview.runJavaScript("setKey(" + idx + ",true)")
//             }
//             if (ev.key === Qt.Key_Tab) {
//                 ev.accepted = true
//                 root.activeMode = (root.activeMode + 1) % 3
//                 if (root.webReady) webview.runJavaScript("setMode(" + root.activeMode + ")")
//             }
//         }
//         Keys.onReleased: function(ev) {
//             var idx = ev.key - Qt.Key_0
//             if (idx >= 0 && idx <= 9) {
//                 var kh = root.keyHeld.slice(); kh[idx] = false; root.keyHeld = kh
//                 if (root.webReady) webview.runJavaScript("setKey(" + idx + ",false)")
//             }
//         }
//
//         // ── WebEngineView (3D scene) ───────────────────────────────────────
//         WebEngineView {
//             id: webview
//             anchors.top: parent.top
//             anchors.left: parent.left
//             anchors.right: showSettings ? settingsPanel.left : parent.right
//             anchors.bottom: buttonBar.top
//             backgroundColor: "#06060f"
//             settings.javascriptEnabled: true
//             settings.localContentCanAccessRemoteUrls: true
//             settings.allowRunningInsecureContent: true
//
//             Timer {
//                 interval: 80; repeat: true; running: true
//                 onTriggered: {
//                     webview.runJavaScript(
//                         "(function(){return typeof setKey === 'function' ? JSON.stringify(window._radLens||[]) : 'NOT_READY'})()",
//                         function(r){
//                             if (r === "NOT_READY" || !r) return;
//                             if (!root.webReady) {
//                                 root.webReady = true;
//                                 root.sendSettingsToWeb();
//                             }
//                             try { root.radLenQml = JSON.parse(r) } catch(e){}
//                         }
//                     )
//                 }
//             }
//
//             Component.onCompleted: webview.loadHtml(htmlContent)
//
//             property string htmlContent: "<!DOCTYPE html>
// <html><head><meta charset='utf-8'>
// <style>
// *{margin:0;padding:0;box-sizing:border-box}
// body{background:#06060f;overflow:hidden}
// canvas{display:block}
// #lbl{
//   position:absolute;top:14px;right:16px;
//   font:12px 'Courier New',monospace;letter-spacing:1.5px;
//   color:rgba(100,160,255,0.65);
//   background:rgba(6,6,20,0.75);
//   border:1px solid rgba(40,80,180,0.35);
//   padding:5px 12px;border-radius:4px;pointer-events:none
// }
// #hint{
//   position:absolute;bottom:10px;left:50%;transform:translateX(-50%);
//   font:10px 'Courier New',monospace;letter-spacing:2px;
//   color:rgba(60,100,200,0.35);pointer-events:none
// }
// </style>
//
// <script id='shaderA_vert' type='x-shader/x-vertex'>
// vec3 normPos = normalize(position);
// float max_d = u_baseR;
// for(int i=0; i<10; i++) {
//     float len = u_radLens[i] * u_mults[i];
//     if(len > 0.0) {
//         float D = u_baseR + (u_globalMax * len);
//         float cos_alpha = u_baseR / D;
//         float alpha = acos(clamp(cos_alpha, -1.0, 1.0));
//         float cos_theta = dot(normPos, u_dirs[i]);
//         float theta = acos(clamp(cos_theta, -1.0, 1.0));
//         if(theta < alpha) {
//             float d = u_baseR / cos(alpha - theta);
//             max_d = max(max_d, d);
//         }
//     }
// }
// vStretch = (max_d - u_baseR) / u_globalMax;
// vec3 transformed = normPos * max_d;
// </script>
//
// <script id='shader_heatmap_frag' type='x-shader/x-fragment'>
// vec3 getTensionColor(float t) {
//     t = clamp(t, 0.0, 1.0);
//     if(t < 0.25) return mix(vec3(0.05, 0.18, 0.85), vec3(0.05, 0.70, 0.85), t/0.25);
//     else if(t < 0.5) return mix(vec3(0.05, 0.70, 0.85), vec3(0.90, 0.95, 0.0), (t-0.25)/0.25);
//     else if(t < 0.75) return mix(vec3(0.90, 0.95, 0.0), vec3(1.0, 0.45, 0.0), (t-0.5)/0.25);
//     else return vec3(1.0, 0.45, 0.0);
// }
// </script>
//
// <script id='shaderB_vel' type='x-shader/x-fragment'>
// uniform float u_radLens[10];
// uniform float u_mults[10];
// uniform vec3 u_dirs[10];
// uniform float u_globalMax;
// uniform float u_baseR;
// void main() {
//     vec2 uv = gl_FragCoord.xy / resolution.xy;
//     vec4 posData = texture2D(texturePosition, uv);
//     float vel = texture2D(textureVelocity, uv).r;
//     float current_radius = posData.r;
//     vec3 normPos = posData.gba;
//
//     float target_d = u_baseR;
//     for(int i=0; i<10; i++) {
//         float len = u_radLens[i] * u_mults[i];
//         if(len > 0.0) {
//             float D = u_baseR + (u_globalMax * len);
//             float alpha = acos(clamp(u_baseR / D, -1.0, 1.0));
//             float theta = acos(clamp(dot(normPos, u_dirs[i]), -1.0, 1.0));
//             if(theta < alpha) {
//                 float d = u_baseR / cos(alpha - theta);
//                 target_d = max(target_d, d);
//             }
//         }
//     }
//
//     float tension = 0.22;
//     float damping = 0.82;
//     float accel = (target_d - current_radius) * tension;
//     float newVel = (vel + accel) * damping;
//     gl_FragColor = vec4(newVel, 0.0, 0.0, 1.0);
// }
// </script>
//
// <script id='shaderB_pos' type='x-shader/x-fragment'>
// uniform float u_baseR;
// void main() {
//     vec2 uv = gl_FragCoord.xy / resolution.xy;
//     vec4 posData = texture2D(texturePosition, uv);
//     float vel = texture2D(textureVelocity, uv).r;
//     float new_radius = posData.r + vel;
//     if(new_radius < u_baseR) { new_radius = u_baseR; }
//     gl_FragColor = vec4(new_radius, posData.gba);
// }
// </script>
//
// <script id='shaderB_vert' type='x-shader/x-vertex'>
// vec4 posData = texture2D(texturePosition, uv);
// float r = posData.r;
// vec3 normPos = posData.gba;
// vStretch = (r - u_baseR) / u_globalMax;
// vec3 transformed = normPos * r;
// </script>
//
// </head><body>
// <div id='lbl'>MODE A — GPU EXACT TAUT</div>
// <div id='hint'>0-9 KEYS  ·  TAB = TOGGLE MODE</div>
// <script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'></script>
// <script src='https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/misc/GPUComputationRenderer.js'></script>
// <script>
//
// // ─── State & Settings ────────────────────────────────────────────────────────
// var keyHeld = new Array(10).fill(false)
// var radLens = new Array(10).fill(0)
// var mode = 0
// window._radLens = radLens
//
// var globalMax = 1.5;
// var mults = new Array(10).fill(1.0);
// var rotForces = new Array(10).fill(1.0);
//
// var DIRS = (function(){
//   var phi = Math.PI*(3-Math.sqrt(5)), a=[]
//   for(var i=0;i<10;i++){
//     var y=1-(i/9)*2, r=Math.sqrt(Math.max(0,1-y*y)), t=phi*i
//     a.push(new THREE.Vector3(Math.cos(t)*r, y, Math.sin(t)*r).normalize())
//   }
//   return a
// })()
//
// var BASE_R = 1.8;
//
// // ─── Renderer / Scene / Camera ────────────────────────────────────────────────
// var renderer = new THREE.WebGLRenderer({antialias:true})
// renderer.setPixelRatio(devicePixelRatio)
// renderer.setSize(innerWidth, innerHeight)
// renderer.setClearColor(0x06060f,1)
// document.body.appendChild(renderer.domElement)
//
// var scene = new THREE.Scene()
// var camera = new THREE.PerspectiveCamera(52, innerWidth/innerHeight, 0.1, 200)
// camera.position.set(0,0,5.8)
// scene.add(new THREE.AmbientLight(0x223355,1.2))
// var dl = new THREE.DirectionalLight(0x6699dd,1.0)
// dl.position.set(4,6,5); scene.add(dl)
// var dl2 = new THREE.DirectionalLight(0xff4422,0.3)
// dl2.position.set(-4,-3,-4); scene.add(dl2)
//
// var solidSphereGeo = new THREE.SphereGeometry(BASE_R * 0.98, 32, 32);
// var solidSphereMat = new THREE.MeshPhongMaterial({
//     color: 0x112244, transparent: true, opacity: 0.5, wireframe: true
// });
// var solidSphere = new THREE.Mesh(solidSphereGeo, solidSphereMat);
// scene.add(solidSphere);
//
// // ─── Main Uniform Container ───────────────────────────────────────────────────
// var sharedUniforms = {
//     u_radLens: { value: radLens },
//     u_dirs: { value: DIRS },
//     u_globalMax: { value: globalMax },
//     u_mults: { value: mults },
//     u_baseR: { value: BASE_R }
// };
//
// // ==============================================================================
// // MODE A & C: EXACT TAUT SHEET (Shader Mesh)
// // ==============================================================================
// var sheetGeo = new THREE.SphereGeometry(BASE_R, 256, 128);
// var sheetMat = new THREE.MeshPhongMaterial({
//     side: THREE.DoubleSide, transparent: true, opacity: 0.95,
//     shininess: 90, specular: new THREE.Color(0x4466cc),
// });
//
// sheetMat.onBeforeCompile = function(shader) {
//     shader.uniforms.u_radLens = sharedUniforms.u_radLens;
//     shader.uniforms.u_dirs = sharedUniforms.u_dirs;
//     shader.uniforms.u_globalMax = sharedUniforms.u_globalMax;
//     shader.uniforms.u_mults = sharedUniforms.u_mults;
//     shader.uniforms.u_baseR = sharedUniforms.u_baseR;
//     sheetMat.userData.shader = shader;
//
//     shader.vertexShader = 'uniform float u_radLens[10];\\nuniform vec3 u_dirs[10];\\nuniform float u_globalMax;\\nuniform float u_mults[10];\\nuniform float u_baseR;\\nvarying float vStretch;\\n' + shader.vertexShader;
//     shader.vertexShader = shader.vertexShader.replace(
//         '#include <begin_vertex>', document.getElementById('shaderA_vert').textContent
//     );
//
//     shader.fragmentShader = 'varying float vStretch;\\n' + document.getElementById('shader_heatmap_frag').textContent + shader.fragmentShader;
//     shader.fragmentShader = shader.fragmentShader.replace(
//         'vec4 diffuseColor = vec4( diffuse, opacity );',
//         'vec3 tensionCol = getTensionColor(vStretch);\\nvec4 diffuseColor = vec4( tensionCol, opacity );'
//     );
// };
// var sheetMesh = new THREE.Mesh(sheetGeo, sheetMat);
// scene.add(sheetMesh);
//
// // ==============================================================================
// // MODE B: GPGPU RADIAL SPRING PHYSICS
// // ==============================================================================
// var WIDTH = 128, HEIGHT = 128;
// var gpuCompute, posVariable, velVariable, gpgpuMat, gpgpuMesh;
//
// if ( typeof THREE.GPUComputationRenderer !== 'undefined' ) {
//     gpuCompute = new THREE.GPUComputationRenderer(WIDTH, HEIGHT, renderer);
//     var dtPosition = gpuCompute.createTexture();
//     var dtVelocity = gpuCompute.createTexture();
//     var pArray = dtPosition.image.data;
//     var vArray = dtVelocity.image.data;
//
//     for (var j = 0; j < HEIGHT; j++) {
//         for (var i = 0; i < WIDTH; i++) {
//             var idx = (j * WIDTH + i) * 4;
//             var u = i / (WIDTH - 1);
//             var v = j / (HEIGHT - 1);
//             var phi = v * Math.PI;
//             var theta = u * Math.PI * 2;
//             pArray[idx + 0] = BASE_R;
//             pArray[idx + 1] = Math.sin(phi) * Math.cos(theta);
//             pArray[idx + 2] = Math.cos(phi);
//             pArray[idx + 3] = Math.sin(phi) * Math.sin(theta);
//             vArray[idx + 0] = 0; vArray[idx + 1] = 0; vArray[idx + 2] = 0; vArray[idx + 3] = 0;
//         }
//     }
//
//     velVariable = gpuCompute.addVariable('textureVelocity', document.getElementById('shaderB_vel').textContent, dtVelocity);
//     posVariable = gpuCompute.addVariable('texturePosition', document.getElementById('shaderB_pos').textContent, dtPosition);
//
//     gpuCompute.setVariableDependencies(velVariable, [posVariable, velVariable]);
//     gpuCompute.setVariableDependencies(posVariable, [posVariable, velVariable]);
//
//     velVariable.material.uniforms = sharedUniforms;
//     posVariable.material.uniforms = sharedUniforms;
//     gpuCompute.init();
//
//     var gpgpuGeo = new THREE.PlaneGeometry(BASE_R * 2, BASE_R * 2, WIDTH - 1, HEIGHT - 1);
//     gpgpuMat = new THREE.MeshPhongMaterial({
//         side: THREE.DoubleSide, transparent: true, opacity: 0.95,
//         shininess: 90, specular: new THREE.Color(0x4466cc)
//     });
//
//     gpgpuMat.onBeforeCompile = function(shader) {
//         shader.uniforms.texturePosition = { value: null };
//         shader.uniforms.u_baseR = sharedUniforms.u_baseR;
//         shader.uniforms.u_globalMax = sharedUniforms.u_globalMax;
//         gpgpuMat.userData.shader = shader;
//
//         shader.vertexShader = 'uniform sampler2D texturePosition;\\nuniform float u_baseR;\\nuniform float u_globalMax;\\nvarying float vStretch;\\n' + shader.vertexShader;
//         shader.vertexShader = shader.vertexShader.replace(
//             '#include <begin_vertex>', document.getElementById('shaderB_vert').textContent
//         );
//
//         shader.fragmentShader = 'varying float vStretch;\\n' + document.getElementById('shader_heatmap_frag').textContent + shader.fragmentShader;
//         shader.fragmentShader = shader.fragmentShader.replace(
//             'vec4 diffuseColor = vec4( diffuse, opacity );',
//             'vec3 tensionCol = getTensionColor(vStretch);\\nvec4 diffuseColor = vec4( tensionCol, opacity );'
//         );
//     };
//
//     gpgpuMesh = new THREE.Mesh(gpgpuGeo, gpgpuMat);
//     gpgpuMesh.visible = false;
//     scene.add(gpgpuMesh);
// }
//
// // ─── Animation Loop ───────────────────────────────────────────────────────────
// var clock=new THREE.Clock();
// var currentRotation = new THREE.Quaternion(); // Master rotation state
//
// function animate(){
//     requestAnimationFrame(animate)
//     var dt=Math.min(clock.getDelta(),0.05)
//
//     // Update Envelopes
//     for(var i=0;i<10;i++){
//         var tgt=keyHeld[i]?1:0
//         radLens[i]+=(tgt-radLens[i])*Math.min(1,dt*5.5)
//     }
//     window._radLens=radLens.slice()
//
//     // ── SUMMED ROTATION LOGIC ──
//     var rotAxis = new THREE.Vector3(0,0,0);
//     for(var i=0; i<10; i++) {
//         if(radLens[i] > 0.01) {
//             var force = radLens[i] * rotForces[i];
//             var dir = DIRS[i].clone().multiplyScalar(force);
//             rotAxis.add(dir);
//         }
//     }
//
//     if(rotAxis.lengthSq() > 0.0001) {
//         var speed = rotAxis.length();
//         rotAxis.normalize();
//         var q = new THREE.Quaternion().setFromAxisAngle(rotAxis, speed * dt * 0.5);
//         currentRotation.premultiply(q);
//     } else {
//         // Subtle ambient idle rotation
//         var qIdle = new THREE.Quaternion().setFromAxisAngle(new THREE.Vector3(0,1,0), 0.1 * dt);
//         currentRotation.premultiply(qIdle);
//     }
//
//     solidSphere.quaternion.copy(currentRotation);
//     sheetMesh.quaternion.copy(currentRotation);
//     if(gpgpuMesh) gpgpuMesh.quaternion.copy(currentRotation);
//
//     // ── Handle Modes ──
//     // Mode 0: GPU Taut (Base 1.8)
//     // Mode 1: GPGPU Bounce (Base 1.8)
//     // Mode 2: GPU Coreless / Crystals (Base 0.01)
//
//     if(mode === 2) {
//         sharedUniforms.u_baseR.value = 0.01;
//         solidSphere.visible = false;
//     } else {
//         sharedUniforms.u_baseR.value = BASE_R;
//         solidSphere.visible = (mode === 0);
//     }
//
//     if(mode === 0 || mode === 2) {
//         sheetMesh.visible = true;
//         if(gpgpuMesh) gpgpuMesh.visible = false;
//     } else {
//         sheetMesh.visible = false;
//         if(gpuCompute && gpgpuMesh) {
//             gpgpuMesh.visible = true;
//             gpuCompute.compute();
//             if(gpgpuMat.userData.shader) {
//                 gpgpuMat.userData.shader.uniforms.texturePosition.value = gpuCompute.getCurrentRenderTarget(posVariable).texture;
//             }
//         }
//     }
//
//     renderer.render(scene,camera)
// }
//
// function setKey(i,v){ keyHeld[i]=v }
// function setMode(m){
//     mode=m
//     var labels = ['MODE A — GPU EXACT TAUT', 'MODE B — GPGPU PHYSICS BOUNCE', 'MODE C — CORELESS CRYSTAL'];
//     document.getElementById('lbl').textContent = labels[m];
// }
// function updateSettings(gMax, mArr, fArr) {
//     globalMax = gMax;
//     mults = mArr;
//     rotForces = fArr;
// }
//
// window.addEventListener('resize',function(){
//     camera.aspect=innerWidth/innerHeight
//     camera.updateProjectionMatrix()
//     renderer.setSize(innerWidth,innerHeight)
// })
//
// animate()
// </script></body></html>"
//         }
//
//         // ── Settings Panel ────────────────────────────────────────────────────────
//         Rectangle {
//             id: settingsPanel
//             width: 250
//             anchors.top: parent.top
//             anchors.bottom: buttonBar.top
//             anchors.right: parent.right
//             color: "#0a0c1c"
//             border.color: "#181f42"
//             border.width: 1
//             visible: root.showSettings
//
//             Column {
//                 anchors.fill: parent
//                 anchors.margins: 10
//                 spacing: 15
//
//                 Text { text: "GLOBAL MAX LENGTH"; color: "#99bbff"; font.pixelSize: 12 }
//                 Slider {
//                     width: parent.width
//                     from: 0.5; to: 3.0; value: root.globalMaxLength
//                     onValueChanged: { root.globalMaxLength = value; root.sendSettingsToWeb(); }
//                 }
//
//                 Text { text: "PER-KEY MULTIPLIER & FORCE"; color: "#99bbff"; font.pixelSize: 12 }
//                 ListView {
//                     width: parent.width
//                     height: 400
//                     model: 10
//                     clip: true
//                     delegate: Row {
//                         spacing: 10
//                         Text { text: "K" + index; color: "#ffffff"; width: 20; anchors.verticalCenter: parent.verticalCenter }
//                         Slider {
//                             width: 80; from: 0.1; to: 3.0; value: root.keyMultipliers[index]
//                             onValueChanged: { var m=root.keyMultipliers; m[index]=value; root.keyMultipliers=m; root.sendSettingsToWeb(); }
//                         }
//                         Slider {
//                             width: 80; from: 0.0; to: 5.0; value: root.keyRotForces[index]
//                             onValueChanged: { var f=root.keyRotForces; f[index]=value; root.keyRotForces=f; root.sendSettingsToWeb(); }
//                         }
//                     }
//                 }
//             }
//         }
//
//         // ── Button bar ────────────────────────────────────────────────────────────
//         Rectangle {
//             id: buttonBar
//             anchors.bottom: parent.bottom
//             anchors.left: parent.left
//             anchors.right: parent.right
//             height: 90
//             color: "#08080f"
//
//             Rectangle {
//                 anchors.top: parent.top; anchors.left: parent.left; anchors.right: parent.right
//                 height: 1; color: "#141830"
//             }
//
//             Row {
//                 anchors.centerIn: parent
//                 spacing: 6
//
//                 Repeater {
//                     model: 10
//                     delegate: Item {
//                         id: btnItem
//                         width: 74; height: 70
//
//                         property real s: root.radLenQml[index] || 0.0
//                         property bool h: root.keyHeld[index]
//
//                         Rectangle {
//                             anchors.centerIn: parent
//                             width: parent.width+6; height: parent.height+6; radius: 12
//                             color: "transparent"
//                             border.width: 2
//                             border.color: glowColor(btnItem.s)
//                             opacity: btnItem.h ? 0.85 : 0
//                             Behavior on opacity { NumberAnimation { duration: 80 } }
//                             function glowColor(t) {
//                                 if(t < 0.5) return Qt.rgba(0.1, 0.35+t, 1.0, 1)
//                                 return Qt.rgba(1.0, 0.85-(t-0.5)*1.5, 0.0, 1)
//                             }
//                         }
//
//                         Rectangle {
//                             anchors.fill: parent; radius: 8
//                             color: btnItem.h ? "#101828" : "#0a0b16"
//                             border.color: "#151d38"; border.width: 1
//                             Behavior on color { ColorAnimation { duration: 90 } }
//
//                             Rectangle {
//                                 anchors.bottom: parent.bottom
//                                 anchors.left: parent.left; anchors.right: parent.right
//                                 anchors.margins: 5
//                                 height: 3; radius: 1.5
//                                 color: "#141830"
//                                 Rectangle {
//                                     anchors.left: parent.left; anchors.top: parent.top; anchors.bottom: parent.bottom
//                                     width: parent.width * btnItem.s; radius: 1.5
//                                     color: barColor(btnItem.s)
//                                     function barColor(t) {
//                                         if(t<0.5) return Qt.rgba(0.05, 0.25+t*1.1, 0.9, 1)
//                                         return Qt.rgba(1.0, 0.9-(t-0.5)*1.7, 0.0, 1)
//                                     }
//                                 }
//                             }
//
//                             Column {
//                                 anchors.centerIn: parent; anchors.verticalCenterOffset: -4; spacing: 2
//                                 Text {
//                                     anchors.horizontalCenter: parent.horizontalCenter
//                                     text: index; font.pixelSize: 22; font.family: "Courier New"
//                                     color: btnItem.h ? "#99bbff" : "#2a3660"
//                                     Behavior on color { ColorAnimation { duration: 90 } }
//                                 }
//                                 Text {
//                                     anchors.horizontalCenter: parent.horizontalCenter
//                                     text: Math.round(btnItem.s*100)+"%"
//                                     font.pixelSize: 9; font.family: "Courier New"
//                                     color: btnItem.h ? "#556688" : "#1a2040"
//                                 }
//                             }
//                         }
//
//                         scale: btnItem.h ? 1.07 : 1.0
//                         Behavior on scale { NumberAnimation { duration: 80; easing.type: Easing.OutBack } }
//
//                         MouseArea {
//                             anchors.fill: parent
//                             onPressed: {
//                                 var kh=root.keyHeld.slice(); kh[index]=true; root.keyHeld=kh
//                                 if (root.webReady) webview.runJavaScript("setKey("+index+",true)")
//                             }
//                             onReleased: {
//                                 var kh=root.keyHeld.slice(); kh[index]=false; root.keyHeld=kh
//                                 if (root.webReady) webview.runJavaScript("setKey("+index+",false)")
//                             }
//                         }
//                     }
//                 }
//             }
//         }
//
//         // ── Settings Toggle ───────────────────────────────────────────────────────
//         Rectangle {
//             anchors.bottom: buttonBar.top; anchors.right: modeToggle.left
//             anchors.margins: 12; anchors.bottomMargin: 10
//             width: 100; height: 30; radius: 5
//             color: root.showSettings ? "#1a224a" : "#0a0c1c"; border.color: "#181f42"; border.width: 1
//             Text {
//                 anchors.centerIn: parent; text: "SETTINGS"
//                 font.pixelSize: 10; font.family: "Courier New"; font.letterSpacing: 1.5; color: "#3355aa"
//             }
//             MouseArea {
//                 anchors.fill: parent
//                 onClicked: root.showSettings = !root.showSettings
//             }
//         }
//
//         // ── Mode label / toggle ───────────────────────────────────────────────────
//         Rectangle {
//             id: modeToggle
//             anchors.bottom: buttonBar.top; anchors.right: parent.right
//             anchors.margins: 12; anchors.bottomMargin: 10
//             width: 250; height: 30; radius: 5
//             color: "#0a0c1c"; border.color: "#181f42"; border.width: 1
//             Text {
//                 anchors.centerIn: parent
//                 text: root.activeMode===0 ? "MODE A · GPU EXACT TAUT" : (root.activeMode===1 ? "MODE B · GPGPU PHYSICS" : "MODE C · CORELESS CRYSTAL")
//                 font.pixelSize: 10; font.family: "Courier New"; font.letterSpacing: 1.5
//                 color: "#3355aa"
//             }
//             MouseArea {
//                 anchors.fill: parent
//                 onClicked: {
//                     root.activeMode=(root.activeMode+1)%3
//                     if (root.webReady) webview.runJavaScript("setMode("+root.activeMode+")")
//                 }
//             }
//         }
//     }
// }

//
// import QtQuick
// import QtQuick.Controls
// import QtWebEngine
//
// Window {
//     id: rootWindow
//     width: 1024; height: 1000
//     visible: true
//     title: "Quad-Core Kinetic Fog: Particle Scaler"
//     color: "black"
//
//     property bool isPullMode: false
//     property bool isWebReady: false
//     property int keyMask: 0
//     property bool isOpenWorld: false
//     property bool shieldsVisible: true
//     property int maxKEYS: 20
//
//     // --- 1. THE INPUT POLLER ---
//     // --- 1. THE INPUT POLLER ---
//     Timer {
//         id: loopTimer
//         interval: 32 // Increase to 32ms (30fps) to save CPU/GPU bandwidth
//         running: rootWindow.isWebReady
//         repeat: true
//         onTriggered: {
//             // Only send if keys are actually being pressed
//             if (keyMask > 0 || lastMask !== keyMask) {
//                 webView.runJavaScript(`updateAllShields(${keyMask})`);
//                 lastMask = keyMask;
//             }
//         }
//         property int lastMask: 0
//     }
//
//     // --- 2. GLOBAL KEY CATCHER ---
//     // --- 2. GLOBAL KEY CATCHER (1-9 and 0) ---
//     Item {
//         id: catcher
//         anchors.fill: parent
//         focus: true
//         Keys.onPressed: (event) => {
//             if (event.isAutoRepeat) return;
//
//             // Map 1-9 (Qt.Key_1 is 0x31) to bits 0-8
//             if (event.key >= Qt.Key_1 && event.key <= Qt.Key_9) {
//                 keyMask |= (1 << (event.key - Qt.Key_1));
//             }
//             // Map 0 (Qt.Key_0) to bit 9
//             else if (event.key === Qt.Key_0) {
//                 keyMask |= (1 << 9);
//             }
//             else if (event.key === Qt.Key_Space) {
//                 rootWindow.isPullMode = !rootWindow.isPullMode;
//                 updateMode();
//             }
//         }
//         Keys.onReleased: (event) => {
//             if (event.isAutoRepeat) return;
//
//             if (event.key >= Qt.Key_1 && event.key <= Qt.Key_9) {
//                 keyMask &= ~(1 << (event.key - Qt.Key_1));
//             }
//             else if (event.key === Qt.Key_0) {
//                 keyMask &= ~(1 << 9);
//             }
//         }
//     }
//
// property string kineticHtml: "
// <!DOCTYPE html>
// <html>
// <head>
//     <style>
//         body { margin: 0; overflow: hidden; background: #000; font-family: sans-serif; }
//         #error-msg {
//             display: none; color: white; position: absolute; top: 50%; width: 100%;
//             text-align: center; transform: translateY(-50%);
//         }
//     </style>
//
//     <script>
//         function logMsg(m) { console.log('[ENGINE CHECK] ' + m); }
//
//         function injectScript(src, nextStep, successMsg) {
//             var s = document.createElement('script');
//             s.src = src;
//             s.onload = function() {
//                 logMsg(successMsg);
//                 if (window.startEngine) window.startEngine(); // Start the engine ONLY after success
//             };
//             s.onerror = nextStep;
//             document.head.appendChild(s);
//         }
//
//         // Phase 3: CDN Fallback
//         function tryCDN() {
//             logMsg('Checking CDN...');
//             injectScript(
//                 'https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js',
//                 function() {
//                     logMsg('All loads failed.');
//                     document.getElementById('error-msg').style.display = 'block';
//                 },
//                 'CDN Success'
//             );
//         }
//
//         // Phase 2: Parent Folder
//         function tryParent() {
//             logMsg('Checking parent folder...');
//             injectScript('../three.min.js', tryCDN, 'Parent folder Success');
//         }
//
//         // Phase 1: Local Folder
//         window.addEventListener('load', function() {
//             logMsg('Checking local folder...');
//             // We use location.href to get the absolute base path
//             var basePath = window.location.href.substring(0, window.location.href.lastIndexOf('/') + 1);
//             injectScript(basePath + 'three.min.js', tryParent, 'Local folder Success');
//         });
//     </script>
// </head>
// <body>
//     <div id='error-msg'>
//         <h1 style='color: #ff4444;'>FATAL ERROR</h1>
//         <p>Engine (three.min.js) not found in local folders and no internet available.</p>
//     </div>
//
//     <script>
//             window.startEngine = function() {
//             if (typeof THREE === 'undefined') return; // Safety check
//
//             logMsg('Engine ready. Initializing GPU...');
//             // TOP OF SCRIPT
//             const WIDTH = 1024;
//         const maxKEYSJS = 20;
//         window.friction = 0.995;
//         window.spinPower = 100;
//         window.wallBounce = 0.8;
//         window.initialPush = 0.35;
//
//         window.setPhysics = (f, s, w, p) => {
//             window.friction = f; window.spinPower = s;
//             window.wallBounce = w; window.initialPush = p;
//         };
//         window.setMode = (isPull) => { pullModeActive = isPull; };
//         window.setOpenWorld = (state) => { openWorldActive = state; };
//
//                     // --- THE GPU ENGINE ---
//         // --- THE CORRECTED GPU ENGINE ---
//
//
//         var GPUComputationRenderer = function( sizeX, sizeY, renderer ) {
//             this.variables = [];
//             var scene = new THREE.Scene();
//             var camera = new THREE.Camera();
//             camera.position.z = 1;
//             var mesh = new THREE.Mesh(new THREE.PlaneGeometry(2, 2));
//             scene.add(mesh);
//
//            this.addVariable = function( name, shader ) {
//                 // Detect support automatically
//                 const gl = renderer.getContext();
//                 const hasFloat = !!gl.getExtension('OES_texture_float');
//                 const type = hasFloat ? THREE.FloatType : THREE.HalfFloatType;
//
//                 var material = new THREE.ShaderMaterial({
//                     uniforms: {
//                         texturePosition: { value: null },
//                         textureVelocity: { value: null },
//                         uSpheres: { value: new Array(maxKEYSJS).fill(0).map(()=>new THREE.Vector3()) },
//                         uActive: { value: new Float32Array(maxKEYSJS) },
//                         uPulls: { value: new Float32Array(maxKEYSJS) },
//                         uFriction: { value: 0.995 },
//                         uPushForces: { value: new Float32Array(maxKEYSJS).fill(0.35) },
//                         uPullMode: { value: false },
//
//                         uOpenWorld: { value: false } // <--- ADD THIS LINE HERE
//                     },
//                     vertexShader: 'varying vec2 vUv; void main() { vUv = uv; gl_Position = vec4(position, 1.0); }',
//                     fragmentShader: shader
//                 });
//
//                 var variable = { name: name, material: material, renderTargets: [], currentRT: 0 };
//
//                 for (let i = 0; i < 2; i++) {
//                     variable.renderTargets[i] = new THREE.WebGLRenderTarget(sizeX, sizeY, {
//                         type: type, // Uses the best type found above
//                         format: THREE.RGBAFormat,
//                         minFilter: THREE.NearestFilter,
//                         magFilter: THREE.NearestFilter
//                     });
//                 }
//                 this.variables.push(variable);
//                 return variable;
//             };
//
//             this.init = function() { console.log('GPU: Float32 Ping-Pong Ready.'); };
//
//             this.compute = function() {
//                 const posVar = this.variables.find(x => x.name === 'texturePosition');
//                 const velVar = this.variables.find(x => x.name === 'textureVelocity');
//
//                 this.variables.forEach(v => {
//                     // 1. Point to the data we generated in the PREVIOUS frame
//                     v.material.uniforms.texturePosition.value = posVar.renderTargets[posVar.currentRT].texture;
//                     v.material.uniforms.textureVelocity.value = velVar.renderTargets[velVar.currentRT].texture;
//
//                     // 2. Switch to the OTHER target (Ping-Pong)
//                     v.currentRT = 1 - v.currentRT;
//
//                     // 3. Render directly into it (No Copying = No Crash)
//                     renderer.setRenderTarget(v.renderTargets[v.currentRT]);
//                     mesh.material = v.material;
//                     renderer.render(scene, camera);
//                 });
//
//                 renderer.setRenderTarget(null);
//             };
//         };
//         const velShader = `
//             uniform sampler2D texturePosition;
//             uniform sampler2D textureVelocity;
//             uniform vec3 uSpheres[${maxKEYSJS}];
//             uniform float uActive[${maxKEYSJS}];
//             uniform float uPulls[${maxKEYSJS}];
//             uniform float uFriction;
//             uniform float uPushForces[${maxKEYSJS}];
//             uniform bool uPullMode, uOpenWorld;
//             varying vec2 vUv;
//
//             void main() {
//                 vec3 pos = texture2D(texturePosition, vUv).xyz;
//                 vec3 vel = texture2D(textureVelocity, vUv).xyz;
//
//                 // BOUNCE: If outside radius 12, reflect velocity inward
//                 if (!uOpenWorld && length(pos) > 12.0) {
//                     vec3 normal = normalize(pos);
//                     vel = reflect(vel, normal) * 0.5;
//                 }
//
//                 for(int i = 0; i < ${maxKEYSJS}; i++) {
//                     if (uActive[i] < 0.5) continue;
//                     vec3 sPos = uSpheres[i];
//                     vec3 dir = pos - sPos;
//                     float d = length(dir);
//                     if (d < 0.001) d = 0.001;
//                     vec3 n = dir / d;
//
//                     if (uPullMode) {
//                         vel -= n * (uPulls[i] / (d * 0.4 + 0.1));
//                     } else if (d < 1.65) {
//                         vel += n * uPushForces[i] ;
//                     }
//                 }
//
//                 vel *= uFriction;
//                 gl_FragColor = vec4(vel, 1.0);
//             }
//         `;
//
//         const posShader = `
//             uniform sampler2D texturePosition;
//             uniform sampler2D textureVelocity;
//             uniform bool uOpenWorld;
//             varying vec2 vUv;
//
//             float rand(vec2 co){ return fract(sin(dot(co, vec2(12.9898, 78.233))) * 43758.5453); }
//
//             void main() {
//                 vec3 pos = texture2D(texturePosition, vUv).xyz;
//                 vec3 vel = texture2D(textureVelocity, vUv).xyz;
//
//                 // Start particles in a 3D cloud if they are at (0,0,0)
//                 // if(length(pos) < 0.01) {
//                 //     pos = vec3(rand(vUv)-0.5, rand(vUv+0.1)-0.5, rand(vUv+0.2)-0.5) * 10.0;
//                 // }
//                 // if(length(pos) < 0.01) {
//                 //     // 1. Create a random direction vector
//                 //     vec3 randDir = vec3(
//                 //         rand(vUv) - 0.5,
//                 //         rand(vUv + 0.1) - 0.5,
//                 //         rand(vUv + 0.2) - 0.5
//                 //     );
//                 //
//                 //     // 2. Normalize it to get a point on a unit sphere shell
//                 //     vec3 unitDir = normalize(randDir);
//                 //
//                 //     // 3. Scale by a random radius (0.0 to 12.0)
//                 //     // Using pow(rand, 0.333) ensures an even distribution throughout the volume
//                 //     // (otherwise they clump too much in the center)
//                 //     float dist = pow(rand(vUv + 0.3), 0.333) * 11.5;
//                 //
//                 //     pos = unitDir * dist;
//                 // }
//                 if(length(pos) < 0.01) {
//                     vec3 randDir = vec3(rand(vUv)-0.5, rand(vUv+0.1)-0.5, rand(vUv+0.2)-0.5);
//                     vec3 unitDir = normalize(randDir);
//
//                     // To fill the WHOLE world sphere (12.0), we scale by 12.0
//                     // The pow(rand, 0.333) ensures the particles don't clump at the center
//                     float dist = pow(rand(vUv + 0.3), 0.333) * 12.0;
//
//                     pos = unitDir * dist;
//                 }
//
//                 pos += vel;
//
//                 if (!uOpenWorld && length(pos) > 12.0) {
//                     pos = normalize(pos) * 11.9;
//                 }
//
//                 gl_FragColor = vec4(pos, 1.0);
//             }
//         `;
//                 window.spherePositions = [];
//                 window.shields = [];
//                 window.activeStates = new Array(maxKEYSJS).fill(false);
//                 window.pullForces = new Array(maxKEYSJS).fill(0.02); // Default pull value
//                 window.pushForces = new Array(maxKEYSJS).fill(0.35);
//                 let pullModeActive = false;
//                 let openWorldActive = false;
//                 window.friction = 0.995; window.spinPower = 100; window.wallBounce = 0.8; window.initialPush = 0.35;
//                 const scene = new THREE.Scene();
//                 const camera = new THREE.PerspectiveCamera(75, window.innerWidth/window.innerHeight, 0.1, 1000);
//
//                 const renderer = new THREE.WebGLRenderer({ antialias: false });
//                 // 1. FORCE EXTENSIONS (Required for Float32 Ping-Pong)
//                 const gl = renderer.getContext();
//                 if (!gl.getExtension('OES_texture_float')) {
//                     console.error('Float textures not supported! Falling back to Half-Float.');
//                     gl.getExtension('OES_texture_half_float');
//                 }
//                 gl.getExtension('OES_texture_float_linear');
//                 console.log('GPU: Forced legacy texture mode for stability.');
//                 renderer.setSize(window.innerWidth, window.innerHeight);
//                 document.body.appendChild(renderer.domElement);
//                 const mainGroup = new THREE.Group();
//                 scene.add(mainGroup);
//
//                 // SYSTEM 1: SYMMETRIC
//                 let fieldsVisible = true;
//                 window.setFieldVisibility = (state) => {
//                     fieldsVisible = state; // Update the master boolean
//                     window.shields.forEach(s => {
//                         s.visible = state; // Hide/Show immediately
//                     });
//                 };
//                 window.genSymmetric = (scale) => {
//                     let pts = [];
//                     if (maxKEYSJS % 2 !== 0) pts.push({x:0, y:0, z:0});
//                     const dirs = [[1,0,0], [0,1,0], [0,0,1], [1,1,1], [1,1,0], [0,1,1], [1,0,1]];
//                     let i = 0;
//                     while(pts.length < maxKEYSJS) {
//                         let d = dirs[i % dirs.length];
//                         let m = 1 + Math.floor(i / dirs.length) * 0.8;
//                         pts.push({x: d[0]*m*scale, y: d[1]*m*scale, z: d[2]*m*scale});
//                         if (pts.length < maxKEYSJS)
//                             pts.push({x: -d[0]*m*scale, y: -d[1]*m*scale, z: -d[2]*m*scale});
//                         i++;
//                     }
//                     return pts;
//                 };
//
//                 // SYSTEM 2: FIBONACCI 3D
//                 window.genFibonacci = (scale) => {
//                     let pts = [];
//                     const phi = Math.PI * (3 - Math.sqrt(5));
//                     for (let i = 0; i < maxKEYSJS; i++) {
//                         let y = 1 - (i / (maxKEYSJS - 1)) * 2;
//                         let r = Math.sqrt(1 - y * y);
//                         let theta = phi * i;
//                         pts.push({ x: Math.cos(theta)*r*scale, y: y*scale, z: Math.sin(theta)*r*scale });
//                     }
//                     return pts;
//                 };
//
//                 // Interpretation of the Bitmask
//                 window.updateAllShields = (mask) => {
//                     for(let i = 0; i < maxKEYSJS; i++) {
//                         let isPressed = (mask & (1 << i)) !== 0;
//
//                         // 1. Force state updates for the GPU regardless of visuals
//                         window.activeStates[i] = isPressed;
//
//                         if(window.shields[i]) {
//                             // 2. Update colors/opacity so they are ready IF we turn them back on
//                             window.shields[i].material.opacity = isPressed ? 0.6 : 0.05;
//                             window.shields[i].material.color.setHex(isPressed ? (pullModeActive ? 0xaa00ff : 0x00ff88) : 0x00ffff);
//
//                             // 3. THE FIX: Only allow the shield to be visible if the MASTER toggle is ON
//                             // If fieldsVisible is false, this stays false forever, even when hitting buttons.
//                             window.shields[i].visible = fieldsVisible && true;
//                         }
//                     }
//                 };
//
//                 window.updateLayout = (type) => {
//                     if (type === 'custom') {
//                         // Just a helper to trigger the QML side if needed
//                         return;
//                     }
//                     window.shields.forEach(s => mainGroup.remove(s));
//                     window.shields = [];
//                     window.spherePositions = (type === 'fibo') ? genFibonacci(6) : genSymmetric(6);
//
//                     // Re-create the spheres based on the new positions
//                     renderShields();
//                 };
//
//                 window.setCustomLayout = (pts) => {
//                     window.shields.forEach(s => mainGroup.remove(s));
//                     window.shields = [];
//                     // Update the global coordinate array used by the animate() loop
//                     window.spherePositions = pts;
//                     renderShields();
//                     console.log(\"--- CUSTOM LAYOUT APPLIED ---\");
//                 };
//
//                 // Helper to keep code clean
//                 function renderShields() {
//                     window.spherePositions.forEach((pos, index) => {
//                         const geom = new THREE.SphereGeometry(1.5, 16, 16);
//                         const mat = new THREE.MeshBasicMaterial({
//                             color: 0x00ffff, wireframe: true, transparent: true, opacity: 0.05
//                         });
//                         const mesh = new THREE.Mesh(geom, mat);
//                         mesh.position.set(pos.x, pos.y, pos.z);
//                         mesh.visible = fieldsVisible; // <--- Add this line
//                         mainGroup.add(mesh);
//                         window.shields.push(mesh);
//                     });
//                 }
//                 window.setPhysics = (f, s, w, p) => {
//                     window.friction = f; window.spinPower = s;
//                     window.wallBounce = w; window.initialPush = p;
//                 };
//                 window.setMode = (isPull) => { pullModeActive = isPull; };
//                 window.setOpenWorld = (state) => { openWorldActive = state; };
//                 window.updateLayout('sync');
//                 camera.position.z = 18;
//                 // Initial Call
//                 window.updateLayout('sync');
//
//                 window.setPullMapping = (mode) => {
//                    if (mode === 'default') {
//                         window.pullForces.fill(0.02);
//                     } else if (mode === 'frequencies') {
//                         for(let i=0; i<maxKEYSJS; i++) {
//                             // Logarithmic scale: 2^(i/12) simulates octaves/semitones
//                             window.pullForces[i] = 0.01 * Math.pow(2, i / 5);
//                         }
//                     }
//                     console.log(\"Pull Forces Updated:\", window.pullForces);
//                 };
//
//                 window.setCustomPulls = (forces) => {
//                     window.pullForces = forces;
//                     console.log(\"Custom Pulls Applied\");
//                 };
//                 window.getPullValue = (index) => {
//                     return (window.pullForces[index] !== undefined) ? window.pullForces[index] : 0.02;
//                 };
//
//                 window.getPushValue = (index) => {
//                     return (window.pushForces[index] !== undefined) ? window.pushForces[index] : 0.35;
//                 };
//                 window.setPushMapping = (mode) => {
//                     if (mode === 'default') {
//                         window.pushForces.fill(window.initialPush || 0.35);
//                     } else if (mode === 'frequencies') {
//                         for(let i=0; i < maxKEYSJS; i++) {
//                             // Ensure window.initialPush isn't null/undefined
//                             let base = window.initialPush || 0.35;
//                             window.pushForces[i] = base * Math.pow(2, i / maxKEYSJS);
//                         }
//                     }
//                 };
//
//                 window.setCustomPush = (forces) => {
//                     window.pushForces = forces;
//                 };
//
//
//         // Add this at the TOP of your <script>
//         window.setPhysics = (f, s, w, p) => {
//             window.friction = f;
//             window.spinPower = s;
//             window.wallBounce = w;
//             window.initialPush = p;
//         };
//         window.setMode = (isPull) => { pullModeActive = isPull; };
//         window.setOpenWorld = (state) => { openWorldActive = state; };
//
//
//
//         // --- 2. THE VISUAL POINTS ---
//         const geometry = new THREE.BufferGeometry();
//         const uvs = new Float32Array(WIDTH * WIDTH * 2);
//         for (let i = 0; i < WIDTH * WIDTH; i++) {
//             uvs[i * 2] = (i % WIDTH) / WIDTH;
//             uvs[i * 2 + 1] = Math.floor(i / WIDTH) / WIDTH;
//         }
//         // Placeholder positions (required by Three.js)
//         geometry.setAttribute('position', new THREE.BufferAttribute(new Float32Array(WIDTH * WIDTH * 3), 3));
//         geometry.setAttribute('uv', new THREE.BufferAttribute(uvs, 2));
//
//
//         const pointsMat = new THREE.ShaderMaterial({
//             uniforms: {
//                 // This MUST be here or the JS can't talk to the shader
//                 texturePosition: { value: null },
//                 uWidth: { value: 512.0 } // Matches your WIDTH constant
//             },
//             vertexShader: `
//             varying vec2 vUv;
//             uniform sampler2D texturePosition;
//             uniform float uWidth;
//
//             void main() {
//                 float id = float(gl_VertexID);
//                 vec2 customUv = vec2(mod(id, uWidth) / uWidth, floor(id / uWidth) / uWidth);
//
//                 vec4 texData = texture2D(texturePosition, customUv);
//                 vec3 pos = texData.xyz;
//
//                 // Visual safety: if everything is 0, scatter them slightly
//                 if(length(pos) < 0.001) {
//                     pos = vec3(customUv.x - 0.5, customUv.y - 0.5, 0.0) * 2.0;
//                 }
//
//                 gl_PointSize = 1.5;
//                 // DIRECT POSITION: No more reconstruction needed
//                 gl_Position = projectionMatrix * modelViewMatrix * vec4(pos, 1.0);
//             }
//         `,
//             fragmentShader: `
//                 void main() {
//                     gl_FragColor = vec4(0.0, 0.8, 1.0, 0.5); // Bright Cyan
//                 }
//             `,
//             depthTest: false,
//             blending: THREE.AdditiveBlending,
//             transparent: true,
//             depthWrite: false
//         });
//
//         const points = new THREE.Points(geometry, pointsMat);
//         mainGroup.add(points);
//
//                 let count = 300000; // Define 'count' globally in the JS scope
//
//                 window.initParticles = (newCount) => {
//                     const target = Math.floor(newCount);
//                     // On GPU, we don't loop through arrays to 'center' them.
//                     // We just tell Three.js how many particles from the 1M texture to show.
//                     count = Math.min(target, WIDTH * WIDTH);
//                     geometry.setDrawRange(0, count);
//                     console.log('Active GPU Particles: ' + count);
//                 };
//                 window.setPhysics = (f, s, w, p) => {
//                     window.friction = f; window.spinPower = s;
//                     window.wallBounce = w; window.initialPush = p;
//                 };
//
//                 window.setMode = (isPull) => { pullModeActive = isPull; };
//
//                 window.setShield = (index, state) => {
//                     window.activeStates[index] = state;
//                     window.shields[index].material.opacity = state ? 0.6 : 0.05;
//                     window.shields[index].material.color.setHex(state ? (pullModeActive ? 0xff00ff : 0xffffff) : 0x00ffff);
//                 };
//
//                 window.friction = 0.995; window.spinPower = 100; window.wallBounce = 0.8; window.initialPush = 0.35;
//                 camera.position.z = 18;
//
//                 // Initial Spawn
//                 window.initParticles(300000);
//                 // --- 3. MOUSE DRAGGING LOGIC ---
//                 let isDragging = false;
//                 let prevMouse = { x: 0, y: 0 };
//
//                 // Start dragging when mouse is pressed
//                 document.addEventListener('mousedown', (e) => {
//                     isDragging = true;
//                     prevMouse.x = e.clientX;
//                     prevMouse.y = e.clientY;
//                 });
//
//                 // Stop dragging when mouse is released
//                 document.addEventListener('mouseup', () => {
//                     isDragging = false;
//                 });
//
//                 // Rotate group based on mouse movement
//                 document.addEventListener('mousemove', (e) => {
//                     if (isDragging) {
//                         const deltaX = e.clientX - prevMouse.x;
//                         const deltaY = e.clientY - prevMouse.y;
//
//                         // Sensitivity (0.005 is a good start)
//                         mainGroup.rotation.y += deltaX * 0.005;
//                         mainGroup.rotation.x += deltaY * 0.005;
//
//                         prevMouse.x = e.clientX;
//                         prevMouse.y = e.clientY;
//                     }
//                 });
//
//
//
//                 let frameTick = 0; // Define this outside animate
//
//
//         // --- 1. INITIALIZE GPU DATA ---
//
//         const gpu = new GPUComputationRenderer(WIDTH, WIDTH, renderer);
//
//
//         const vVar = gpu.addVariable('textureVelocity', velShader);
//         const pVar = gpu.addVariable('texturePosition', posShader);
//         vVar.material.uniforms.uActive.value = new Float32Array(maxKEYSJS).fill(0.0);
//         vVar.material.uniforms.uPulls.value = new Float32Array(maxKEYSJS).fill(0.02);
//
//
//         vVar.material.uniforms.uFriction.value = window.friction;
//
//         gpu.variables = [vVar, pVar];
//         gpu.init();
//
//                 // Inside your animate() function
//             function animate() {
//                 requestAnimationFrame(animate);
//
//                 // SYNC QML DATA TO GPU UNIFORMS
//                 gpu.variables.forEach(v => {
//                     // Sync Sphere Positions
//                     v.material.uniforms.uOpenWorld.value = openWorldActive;
//                     window.spherePositions.forEach((p, i) => {
//                         if (i < maxKEYSJS) v.material.uniforms.uSpheres.value[i].set(p.x, p.y, p.z);
//
//                     });
//                     // Sync Active States (from your keyMask)
//                     for(let i=0; i<maxKEYSJS; i++) {
//                         v.material.uniforms.uActive.value[i] = window.activeStates[i] ? 1.0 : 0.0;
//                         // v.material.uniforms.uPulls.value[i] = window.pullForces[i];
//                         // v.material.uniforms.uPushForces.value[i] = window.pushForces[i];
//
//                     }
//                     v.material.uniforms.uPushForces.value.set(window.pushForces);
//                     v.material.uniforms.uPulls.value.set(window.pullForces);
//                     // Sync Physics Sliders
//                     v.material.uniforms.uFriction.value = window.friction;
//                     v.material.uniforms.uPullMode.value = pullModeActive;
//                 });
//
//                 gpu.compute();
//
//                 const pVar = gpu.variables.find(v => v.name === 'texturePosition');
//                 if (pVar) {
//                     points.material.uniforms.texturePosition.value = pVar.renderTargets[pVar.currentRT].texture;
//                 }
//
//                 renderer.render(scene, camera);
//             }
//                 animate();
//
//                 document.addEventListener('wheel', (e) => {
//                     camera.position.z = Math.min(Math.max(camera.position.z + e.deltaY * 0.01, 5), 50);
//                 });
//                 };
//             </script>
//         </body>
//         </html>
//
//         "
//
//     WebEngineView {
//         id: webView; anchors.fill: parent; backgroundColor: "black"
//         settings.focusOnNavigationEnabled: false
//         onJavaScriptConsoleMessage: (level, message, lineNumber, sourceID) => {
//             console.log("JS LOG [" + lineNumber + "]: " + message);
//         }
//         onLoadingChanged: (loadRequest) => {
//             if (loadRequest.status === WebEngineView.LoadSucceededStatus) {
//                 rootWindow.isWebReady = true;
//                 updatePhysics();
//             }
//         }
//         Component.onCompleted: webView.loadHtml(rootWindow.kineticHtml, Qt.resolvedUrl("."))
//         onFocusChanged: if (focus) catcher.forceActiveFocus()
//     }
//
//     Rectangle {
//         anchors.bottom: parent.bottom; width: parent.width; height: 100; color: "#EE000000"
//         Column {
//             anchors.centerIn: parent; spacing: 8
//
//             Row {
//                 spacing: 20; anchors.horizontalCenter: parent.horizontalCenter
//                 Button {
//                     text: rootWindow.isPullMode ? "MODE: PULL" : "MODE: PUSH"
//                     palette.button: rootWindow.isPullMode ? "#aa00ff" : "#ffffff"
//                     onClicked: { rootWindow.isPullMode = !rootWindow.isPullMode; updateMode(); catcher.forceActiveFocus(); }
//                 }
//                 Repeater {
//                     // Labels 1-9 then 0. Bits are 1 shifted by 0 through 9.
//                     model: [
//                         {l: "1", b: 1}, {l: "2", b: 2}, {l: "3", b: 4}, {l: "4", b: 8}, {l: "5", b: 16},
//                         {l: "6", b: 32}, {l: "7", b: 64}, {l: "8", b: 128}, {l: "9", b: 256}, {l: "0", b: 512}
//                     ]
//                     Button {
//                         width: 40; text: modelData.l
//                         onPressed: { keyMask |= modelData.b; }
//                         onReleased: { keyMask &= ~modelData.b; catcher.forceActiveFocus(); }
//                     }
//                 }
//             }
//         }
//     }
//
//
//     Button {
//         text: "⚙ Settings"
//         anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 10
//         onClicked: settingsPopup.open()
//         z: 10 // Ensure it stays above the web view
//     }
//     Popup {
//         id: customCoordsPopup
//         anchors.centerIn: parent
//         width: 440; height: 550; modal: true; focus: true
//         background: Rectangle { color: "#F0050505"; border.color: "#00ffff"; radius: 10 }
//
//         // When opened, ask JS for the current positions to fill the boxes
//         onOpened: {
//             webView.runJavaScript("window.spherePositions", (result) => {
//                 if (result) {
//                     for (let i = 0; i < result.length; i++) {
//                         let item = coordRepeater.itemAt(i);
//                         if (item) {
//                             item.valX = result[i].x.toFixed(2);
//                             item.valY = result[i].y.toFixed(2);
//                             item.valZ = result[i].z.toFixed(2);
//                         }
//                     }
//                 }
//             });
//         }
//
//         Column {
//             anchors.fill: parent; anchors.margins: 15; spacing: 10
//             Text { text: "Manual Coordinate Entry"; color: "white"; font.bold: true }
//
//             ScrollView {
//                 width: parent.width; height: 420; clip: true
//                 ScrollBar.vertical.policy: ScrollBar.AlwaysOn
//
//                 Column {
//                     id: mainCoordColumn
//                     spacing: 5; width: parent.width - 20
//                     Repeater {
//                         id: coordRepeater
//                         model: maxKEYS
//                         delegate: Row {
//                             spacing: 10
//                             property alias valX: inX.text
//                             property alias valY: inY.text
//                             property alias valZ: inZ.text
//
//                             Text {
//                                 text: "Sph " + index
//                                 color: "#888"
//                                 width: 45
//                                 verticalAlignment: Text.AlignVCenter
//                             }
//                             TextField {
//                                 id: inX
//                                 width: 85
//                                 color: "cyan"
//                                 background: Rectangle { color: "#222" }
//                                 selectByMouse: true
//                             }
//                             TextField {
//                                 id: inY
//                                 width: 85
//                                 color: "cyan"
//                                 background: Rectangle { color: "#222" }
//                                 selectByMouse: true
//                             }
//                             TextField {
//                                 id: inZ
//                                 width: 85
//                                 color: "cyan"
//                                 background: Rectangle { color: "#222" }
//                                 selectByMouse: true
//                             }
//                         }
//                     }
//                 }
//             }
//
//             Row {
//                 spacing: 20; anchors.horizontalCenter: parent.horizontalCenter
//                 Button {
//                     text: "APPLY"; width: 150
//                     onClicked: {
//                         let pts = [];
//                         for(let i=0; i < maxKEYS; i++) {
//                             let row = coordRepeater.itemAt(i);
//                             pts.push({
//                                 x: parseFloat(row.valX || 0),
//                                 y: parseFloat(row.valY || 0),
//                                 z: parseFloat(row.valZ || 0)
//                             });
//                         }
//                         webView.runJavaScript(`setCustomLayout(${JSON.stringify(pts)})`);
//                         customCoordsPopup.close();
//                     }
//                 }
//                 Button { text: "CANCEL"; width: 150; onClicked: customCoordsPopup.close() }
//             }
//         }
//     }
//
//     Popup {
//         id: customPullPopup
//         anchors.centerIn: parent
//         width: 300; height: 500; modal: true; focus: true
//         background: Rectangle { color: "#F0050505"; border.color: "#aa00ff"; radius: 10 }
//
//         onOpened: {
//             webView.runJavaScript("window.pullForces", (result) => {
//                 if (result) {
//                     for (let i = 0; i < result.length; i++) {
//                         let item = pullRepeater.itemAt(i);
//                         if (item) item.pullVal = result[i].toFixed(4);
//                     }
//                 }
//             });
//         }
//
//         Column {
//             anchors.fill: parent; anchors.margins: 15; spacing: 10
//             Text { text: "Manual Pull Strengths"; color: "white"; font.bold: true }
//
//             ScrollView {
//                 width: parent.width; height: 380; clip: true
//                 Column {
//                     spacing: 5; width: parent.width - 10
//                     Repeater {
//                         id: pullRepeater
//                         model: maxKEYS
//                         delegate: Row {
//                             spacing: 10
//                             property alias pullVal: inP.text
//                             Text { text: "Sph " + index; color: "#888"; width: 50; verticalAlignment: Text.AlignVCenter }
//                             TextField {
//                                 id: inP; width: 100; color: "#aa00ff"
//                                 background: Rectangle { color: "#111" }
//                                 selectByMouse: true
//                             }
//                         }
//                     }
//                 }
//             }
//
//             Button {
//                 text: "APPLY PULLS"; width: parent.width
//                 onClicked: {
//                     let forces = [];
//                     for(let i=0; i < maxKEYS; i++) {
//                         forces.push(parseFloat(pullRepeater.itemAt(i).pullVal || 0.02));
//                     }
//                     webView.runJavaScript(`setCustomPulls(${JSON.stringify(forces)})`);
//                     customPullPopup.close();
//                 }
//             }
//         }
//     }
//     Popup {
//         id: customPushPopup
//         anchors.centerIn: parent
//         width: 300; height: 500; modal: true; focus: true
//         background: Rectangle { color: "#F0050505"; border.color: "#00ff88"; radius: 10 }
//
//         onOpened: {
//             webView.runJavaScript("window.pushForces", (result) => {
//                 if (result) {
//                     for (let i = 0; i < result.length; i++) {
//                         let item = pushRepeater.itemAt(i);
//                         if (item) item.pushVal = result[i].toFixed(4);
//                     }
//                 }
//             });
//         }
//
//         Column {
//             anchors.fill: parent; anchors.margins: 15; spacing: 10
//             Text { text: "Manual Push Strengths"; color: "white"; font.bold: true }
//
//             ScrollView {
//                 width: parent.width; height: 380; clip: true
//                 Column {
//                     spacing: 5; width: parent.width - 10
//                     Repeater {
//                         id: pushRepeater
//                         model: maxKEYS
//                         delegate: Row {
//                             spacing: 10
//                             property alias pushVal: inP.text
//                             Text { text: "Sph " + index; color: "#888"; width: 50; verticalAlignment: Text.AlignVCenter }
//                             TextField {
//                                 id: inP; width: 100; color: "#00ff88"
//                                 background: Rectangle { color: "#111" }
//                                 selectByMouse: true
//                             }
//                         }
//                     }
//                 }
//             }
//             Button {
//                 text: "APPLY PUSHES"; width: parent.width
//                 onClicked: {
//                     let forces = [];
//                     for(let i=0; i < maxKEYS; i++) {
//                         forces.push(parseFloat(pushRepeater.itemAt(i).pushVal || 0.35));
//                     }
//                     webView.runJavaScript(`setCustomPush(${JSON.stringify(forces)})`);
//                     customPushPopup.close();
//                 }
//             }
//         }
//     }
//     Popup {
//         id: settingsPopup
//         x: parent.width - width - 10; y: 60; width: 400; height: 500
//         modal: true; focus: true
//         background: Rectangle { color: "#CC000000"; border.color: "#00ffff"; radius: 10 }
//
//         Column {
//             anchors.fill: parent; anchors.margins: 20; spacing: 15
//
//             Text { text: "Physics & System Settings"; color: "white"; font.bold: true; font.pixelSize: 18 }
//
//             SliderRow { id: countSlider; label: "Particles"; val: 300000; min: 50000; max: 1000000; isInteger: true; onUpdate: { if(isWebReady) webView.runJavaScript(`initParticles(${Math.floor(val)})`) } }
//             SliderRow { id: fSlider; label: "Air Thinness"; val: 0.995; min: 0.98; max: 0.999; onUpdate: updatePhysics() }
//             SliderRow { id: pSlider; label: "Pulse Power"; val: 0.35; min: 0.01; max: 3.0; onUpdate: updatePhysics() }
//             SliderRow { id: sSlider; label: "Spin Force"; val: 100; min: 1; max: 500; onUpdate: updatePhysics() }
//             SliderRow { id: wSlider; label: "Wall Bounciness"; val: 0.8; min: 0.1; max: 1.0; onUpdate: updatePhysics() }
//
//             Button {
//                 text: rootWindow.isOpenWorld ? "WORLD: OPEN" : "WORLD: BOXED"
//                 width: parent.width
//                 onClicked: {
//                     rootWindow.isOpenWorld = !rootWindow.isOpenWorld;
//                     webView.runJavaScript(`setOpenWorld(${rootWindow.isOpenWorld})`);
//                 }
//             }
//
//             Button {
//                 text: shieldsVisible ? "FIELD SPHERES: SHOWN" : "FIELD SPHERES: HIDDEN"
//                 width: parent.width
//                 onClicked: {
//                     shieldsVisible = !shieldsVisible;
//                     webView.runJavaScript(`setFieldVisibility(${shieldsVisible})`);
//                 }
//             }
//
//             ComboBox {
//                 width: parent.width; model: ["Symmetrical", "Fibonacci", "Custom"]
//                 onActivated: (index) => {
//                     if (index === 2) {
//                         customCoordsPopup.open();
//                     } else {
//                         let mode = (index === 0) ? 'sync' : 'fibo';
//                         webView.runJavaScript(`updateLayout('${mode}')`);
//                     }
//                     catcher.forceActiveFocus();
//                 }
//             }
//             Text { text: "Pull Interaction Mapping"; color: "white"; font.bold: true; font.pixelSize: 14 }
//             ComboBox {
//                 width: parent.width
//                 model: ["Default (Uniform)", "Frequencies (2^n)", "Custom Forces"]
//                 onActivated: (index) => {
//                     if (index === 0) webView.runJavaScript("setPullMapping('default')");
//                     else if (index === 1) webView.runJavaScript("setPullMapping('frequencies')");
//                     else if (index === 2) customPullPopup.open();
//                     catcher.forceActiveFocus();
//                 }
//             }
//             Text { text: "Push Interaction Mapping"; color: "white"; font.bold: true; font.pixelSize: 14 }
//             ComboBox {
//                 width: parent.width
//                 model: ["Default (Uniform)", "Frequencies (2^n)", "Custom Forces"]
//                 onActivated: (index) => {
//                     if (index === 0) webView.runJavaScript("setPushMapping('default')");
//                     else if (index === 1) webView.runJavaScript("setPushMapping('frequencies')");
//                     else if (index === 2) customPushPopup.open();
//                     catcher.forceActiveFocus();
//                 }
//             }
//
//             Button { text: "Close"; width: parent.width; onClicked: settingsPopup.close() }
//         }
//     }
//     function updatePhysics() { if(isWebReady) webView.runJavaScript(`setPhysics(${fSlider.val}, ${sSlider.val}, ${wSlider.val}, ${pSlider.val})`) }
//     function updateMode() { if(isWebReady) webView.runJavaScript(`setMode(${rootWindow.isPullMode})`) }
//
//     component SliderRow : Row {
//         property alias label: lbl.text; property alias val: sld.value; property alias min: sld.from; property alias max: sld.to
//         property bool isInteger: false
//         signal update(); spacing: 20
//         Text { id: lbl; color: "white"; width: 220; verticalAlignment: Text.AlignVCenter }
//         Slider {
//             id: sld; width: 260; stepSize: isInteger ? 50000 : 0.0001
//             // Use onMoved but wrap the update in a check to ensure we don't spam the JS bridge
//             onMoved: {
//                 if (rootWindow.isWebReady) {
//                     parent.update();
//                 }
//             }
//             onPressedChanged: if (!pressed) catcher.forceActiveFocus()
// }
//         Text { text: isInteger ? sld.value.toFixed(0) : sld.value.toFixed(4); color: "#00ffff"; width: 80 }
//     }
// }

// import QtQuick
// import QtQuick.Controls
// import QtWebEngine
//
// Window {
//     width: 800
//     height: 900
//     visible: true
//     title: "Candle - Flickering Evaporation"
//     color: "black"
//
//     WebEngineView {
//         id: mainView
//         anchors.fill: parent
//         backgroundColor: "transparent"
//
//         onLoadingChanged: (loadRequest) => {
//             if (loadRequest.status === WebEngineView.LoadSucceededStatus) {
//                 updateFlame(0);
//             }
//         }
//
//         function updateFlame(val) {
//             runJavaScript(`updateCandle(${val});`);
//         }
//
//         readonly property string htmlContainer: `
// <!DOCTYPE html>
// <html>
// <head>
//     <style>
//         @import url('https://fonts.googleapis.com/css?family=Ubuntu:400,400i,700,700i');
//         *, *:before, *:after { margin: 0; padding: 0; box-sizing: border-box; position: absolute; content: ""; }
//         body { background: black; overflow: hidden; width: 100vw; height: 100vh; }
//         #container { width: 100%; height: 100%; display: flex; justify-content: center; align-items: flex-end; padding-bottom: 100px; }
//         .holder { width: 150px; height: 400px; position: relative; }
//
//         .candle {
//           bottom: 0; width: 150px; height: 300px; border-radius: 150px / 40px;
//           background: linear-gradient(#e48825, #e78e0e, #833c03, #4c1a03 50%, #1c0900);
//           box-shadow: inset 20px -30px 50px 0 rgba(0, 0, 0, 0.4), inset -20px 0 50px 0 rgba(0, 0, 0, 0.4);
//         }
//         .candle:before {
//           width: 100%; height: 40px; border-radius: 50%; border: 2px solid #d47401;
//           background: radial-gradient(#eaa121, #8e4901 45%, #b86409 80%);
//         }
//         .thread {
//           width: 6px; height: 36px; top: -17px; left: 50%; z-index: 1;
//           border-radius: 40% 40% 0 0; transform: translateX(-50%);
//           background: linear-gradient(#d6994a, #4b232c, #121212, black, #e8bb31 90%);
//         }
//
//         .flame {
//           width: 24px; height: 120px; left: 50%; transform-origin: 50% 100%;
//           transform: translateX(-50%); bottom: 100%; border-radius: 50% 50% 20% 20%;
//           background: linear-gradient(white 80%, transparent);
//           background-color: white;
//           opacity: 0;
//           max-height: 65vh; /* [cite: 2026-02-02] */
//         }
//
//         /* The Glows */
//         .glow {
//           width: 26px; height: 60px; border-radius: 50% 50% 35% 35%;
//           left: 50%; top: -48px; transform: translateX(-50%);
//           background: rgba(0, 133, 255, .7); opacity: 0;
//           box-shadow: 0 -40px 30px 0 #dc8a0c, 0 40px 50px 0 #dc8a0c;
//         }
//         .blinking-glow {
//           width: 100px; height: 180px; left: 50%; top: -55%; transform: translateX(-50%);
//           border-radius: 50%; background: #ff6000; filter: blur(60px);
//           opacity: 0;
//         }
//
//         /* IGNITED STATE */
//         .ignited .flame, .ignited .glow, .ignited .blinking-glow {
//             opacity: 1;
//             transition: opacity 0.3s ease-in;
//         }
//
//         /* EVAPORATION ANIMATION */
//         .extinguishing .flame {
//             animation: flickerOut 0.4s forwards;
//         }
//         .extinguishing .glow, .extinguishing .blinking-glow {
//             opacity: 0;
//             transition: opacity 0.2s ease-out;
//         }
//
//         @keyframes flickerOut {
//             0% { opacity: 1; transform: translateX(-50%) scale(1); }
//             20% { opacity: 0.8; transform: translateX(-55%) scaleX(0.5) scaleY(1.2); }
//             40% { opacity: 1; transform: translateX(-45%) scaleX(0.8) scaleY(0.8); }
//             60% { opacity: 0.4; transform: translateX(-50%) scaleX(0.2) scaleY(1.5); }
//             100% { opacity: 0; transform: translateX(-50%) translateY(-20px) scale(0); }
//         }
//     </style>
// </head>
// <body>
//     <div id="container">
//         <div class="holder" id="candleHolder">
//             <div class="blinking-glow"></div>
//             <div class="candle">
//                 <div class="thread"></div>
//                 <div class="glow"></div>
//                 <div class="flame"></div>
//             </div>
//         </div>
//     </div>
//     <script>
//         function updateCandle(h) {
//             const holder = document.getElementById('candleHolder');
//             const flame = holder.querySelector('.flame');
//             const blink = holder.querySelector('.blinking-glow');
//
//             if (h > 0) {
//                 holder.classList.remove('extinguishing');
//                 holder.classList.add('ignited');
//                 flame.style.height = (120 + (h * 300)) + 'px';
//                 blink.style.width = (100 + (h * 150)) + 'px';
//                 blink.style.height = (180 + (h * 200)) + 'px';
//                 blink.style.top = (-55 - (h * 30)) + '%';
//             } else {
//                 holder.classList.remove('ignited');
//                 holder.classList.add('extinguishing');
//             }
//         }
//     </script>
// </body>
// </html>
//     `
//         Component.onCompleted: loadHtml(htmlContainer)
//     }
//
//     Timer {
//         id: igniteTimer
//         interval: 16
//         repeat: true
//         onTriggered: {
//             if (ignitionButton.pressed) {
//                 if (flameValue.value < 1.0) {
//                     flameValue.value += speedSlider.value;
//                     mainView.updateFlame(flameValue.value);
//                 }
//             } else {
//                 flameValue.value = 0;
//                 mainView.updateFlame(0);
//                 stop();
//             }
//         }
//     }
//
//     Slider { id: flameValue; visible: false; from: 0.0; to: 1.0; value: 0.0 }
//
//     Column {
//         anchors.bottom: parent.bottom; anchors.horizontalCenter: parent.horizontalCenter; anchors.margins: 40; spacing: 15
//
//         Text { text: "Climb Speed"; color: "white"; font.pixelSize: 12; anchors.horizontalCenter: parent.horizontalCenter }
//         Slider {
//             id: speedSlider
//             from: 0.002; to: 0.05; value: 0.005
//             width: 300
//         }
//
//         Button {
//             id: ignitionButton
//             text: "HOLD TO IGNITE"
//             width: 200; height: 60
//             onPressedChanged: {
//                 if (pressed) igniteTimer.start();
//                 else {
//                     flameValue.value = 0;
//                     mainView.updateFlame(0);
//                 }
//             }
//         }
//     }
// }


// import QtQuick 6.5
// import QtWebEngine 6.5
// import QtQuick.Controls 6.5
// import QtQuick.Layouts 6.5
//
// Window {
//     id: rootWindow
//     width: 1280; height: 950; visible: true
//     title: "Surgical Spectrum v9.2 | Optimized High-Fidelity"
//     color: "#020202"
//
//     readonly property var hexColors: ["#ff3300", "#00ffff", "#ff00ff", "#ffcc00", "#0066ff", "#33ff00", "#ff6666", "#9900ff", "#00ff99", "#ffffff"]
//
//     function safeFloat(val) { let n = parseFloat(val); return isNaN(n) ? 0.0 : n; }
//
//     Timer { id: autoInjectTimer; interval: 50; repeat: false; onTriggered: injectSettings() }
//     function requestInjection() { autoInjectTimer.restart(); }
//
//     function injectSettings() {
//         let cmd = `window.updateSettings(${comboMode.currentIndex}, ${sliderHeight.value}, ${hpdSlider.value}, ${safeFloat(txtX.text)}, ${safeFloat(txtY.text)}, ${safeFloat(txtZ.text)}, ${sliderRotSpeed.value})`;
//         webView.runJavaScript(cmd);
//         keyboardHandler.forceActiveFocus();
//     }
//
//     Component.onCompleted: webView.loadHtml(htmlContent)
//
//     property string htmlContent: "<html><head>
//         <script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'></script>
//         <style>body{margin:0;background:#000;overflow:hidden;}</style>
//     </head><body><script>
//         let scene, camera, renderer, mesh, isReady = false;
//         let p = { m: 0, h: 0.35, d: 1.0, rx: 1, ry: 0, rz: 0, rs: 0.005 };
//
//         const _VS = `
//             uniform float time;
//             uniform float resonance[10];
//             uniform int mode;
//             uniform float maxHeight;
//             uniform float hpd;
//             varying float vVal;
//             varying float vGlow;
//             varying vec3 vNormal;
//             varying vec2 vUv;
//
//             float hash(vec3 p) {
//                 p = fract(p * 0.3183099 + 0.1);
//                 p *= 17.0;
//                 return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
//             }
//             float noise(vec3 x) {
//                 vec3 i = floor(x); vec3 f = fract(x);
//                 f = f*f*(3.0-2.0*f);
//                 return mix(mix(mix(hash(i+vec3(0,0,0)),hash(i+vec3(1,0,0)),f.x),
//                            mix(hash(i+vec3(0,1,0)),hash(i+vec3(1,1,0)),f.x),f.y),
//                        mix(mix(hash(i+vec3(0,0,1)),hash(i+vec3(1,0,1)),f.x),
//                            mix(hash(i+vec3(0,1,1)),hash(i+vec3(1,1,1)),f.x),f.y),f.z);
//             }
//             float fbm(vec3 p) {
//                 float v = 0.0; float a = 0.5;
//                 for (int i = 0; i < 4; i++) { v += a * noise(p); p *= 2.0; a *= 0.5; }
//                 return v;
//             }
//
//             float getNoise(vec3 p, float t) {
//                 if (mode == 0) return (sin(p.x + t) * 0.4 + sin(p.y * 1.1 - t) * 0.4 + sin(p.z * 1.7 + t) * 0.4 + 1.2) / 2.5;
//                 if (mode == 1) return fract(sin(atan(p.y, p.x) * 3.0 + length(p.xy) * 2.0 + t));
//                 if (mode == 2) return sin((p.x + sin(p.x + t*0.2)) * 1.5 + (p.y + sin(p.y + t*0.3)) * 1.1) * 0.3 + 0.5;
//                 if (mode == 3) return fract(length(sin(p + t)) * 0.5 + length(cos(p * 0.8 - t)) * 0.5);
//                 if (mode == 4) return fract(p.x * 0.2 + p.y * 0.2 + sin(p.z + t));
//                 if (mode == 5) return fract(sin(dot(floor(p * 1.5 + t*0.1), vec3(12.9, 78.2, 45.1))) * 437.5);
//                 if (mode == 6) return fbm(p + t * 0.2);
//                 if (mode == 7) return fract(sin(dot(p, vec3(1,7,3))) * (sin(t)*0.5+0.5));
//                 return fract(sin(p.x * 1.2 + p.y * 1.5 + t * 0.2) * 10.0);
//             }
//
//             void main() {
//                 vUv = uv;
//                 vec3 pos = position * 2.5;
//                 float v = getNoise(pos, time * 0.4);
//                 vVal = v;
//                 vNormal = normal;
//                 int id = clamp(int(floor(v * 10.0)), 0, 9);
//                 float res = resonance[id];
//                 vec3 nPos = position;
//
//                 if(res > 0.0) {
//                     float target = float(id);
//                     float dAccum = 0.0;
//                     float steps[3] = float[3](0.04, 0.1, 0.18);
//                     for(int i=0; i<3; i++) {
//                         float e = steps[i];
//                         if(floor(getNoise(pos + vec3(e,0,0), time*0.4)*10.0) == target) dAccum += 0.083;
//                         if(floor(getNoise(pos - vec3(e,0,0), time*0.4)*10.0) == target) dAccum += 0.083;
//                         if(floor(getNoise(pos + vec3(0,e,0), time*0.4)*10.0) == target) dAccum += 0.083;
//                         if(floor(getNoise(pos - vec3(0,e,0), time*0.4)*10.0) == target) dAccum += 0.083;
//                     }
//                     float densityModifier = mix(1.0, pow(dAccum*4.0, 2.0), hpd);
//                     float centerVal = (float(id) * 0.1) + 0.05;
//                     float prox = clamp(1.0 - (abs(v - centerVal) / 0.05), 0.0, 1.0);
//
//                     float h = 0.0;
//                     if(mode == 5) {
//                         h = res * maxHeight * densityModifier * smoothstep(0.0, 1.0, prox) * (sin(time * 10.0) * 0.1 + 0.9);
//                     } else {
//                         float needleProx = pow(prox, 5.0);
//                         float vibration = fract(time * 45.0 + pos.x);
//                         h = res * maxHeight * densityModifier * needleProx * vibration;
//                     }
//
//                     nPos += normal * h;
//                     vGlow = h * 7.0;
//                 }
//                 gl_Position = projectionMatrix * modelViewMatrix * vec4(nPos, 1.0);
//             }
//         `;
//
//         const _FS = `
//             varying float vVal;
//             varying float vGlow;
//             varying vec3 vNormal;
//             varying vec2 vUv;
//             uniform float time;
//
//             void main() {
//                 int id=clamp(int(floor(vVal*10.0)),0,9);
//                 vec3 c[10];
//                 c[0]=vec3(1,.2,0); c[1]=vec3(0,1,1); c[2]=vec3(1,0,1); c[3]=vec3(1,.8,0);
//                 c[4]=vec3(0,.4,1); c[5]=vec3(.2,1,.2); c[6]=vec3(1,.4,.4); c[7]=vec3(.5,0,1);
//                 c[8]=vec3(0,1,.6); c[9]=vec3(1,1,1);
//
//                 // SURFACE DETAILS: Lab Grid and Scanlines
//                 float grid = abs(sin(vUv.x * 60.0)) * abs(sin(vUv.y * 60.0));
//                 grid = step(0.97, grid) * 0.12;
//                 float scan = step(0.98, sin(vUv.y * 200.0 + time * 10.0)) * 0.05;
//
//                 // RIM LIGHT: Calibrated Fresnel (No blinding white)
//                 float rim = pow(1.0 - max(dot(vNormal, vec3(0,0,1)), 0.0), 4.0) * 0.25;
//
//                 vec3 base = c[id] * 0.6;
//                 vec3 glow = c[id] * vGlow;
//                 vec3 finalColor = base + glow + grid + scan + (c[id] * rim);
//
//                 gl_FragColor = vec4(finalColor, 1.0);
//             }
//         `;
//
//         function init() {
//             scene = new THREE.Scene();
//             camera = new THREE.PerspectiveCamera(50, window.innerWidth/window.innerHeight, 0.1, 1000);
//             renderer = new THREE.WebGLRenderer({antialias:true});
//             renderer.setSize(window.innerWidth, window.innerHeight);
//             renderer.setPixelRatio(window.devicePixelRatio > 1 ? 2 : 1);
//             document.body.appendChild(renderer.domElement);
//
//             // OPTIMIZATION: Reduced resolution from 512 to 320 for performance stability
//             mesh = new THREE.Mesh(new THREE.SphereGeometry(2, 320, 320), new THREE.ShaderMaterial({
//                 uniforms: { time:{value:0.0}, resonance:{value:new Float32Array(10)}, mode:{value:0}, maxHeight:{value:0.35}, hpd:{value:1.0} },
//                 vertexShader:_VS, fragmentShader:_FS
//             }));
//             scene.add(mesh); camera.position.z = 7;
//
//             window.updateVibe = (id, v) => { if(mesh) mesh.material.uniforms.resonance.value[id] = v; };
//             window.updateSettings = (m, h, d, rx, ry, rz, rs) => {
//                 p = { m, h, d, rx, ry, rz, rs };
//                 mesh.material.uniforms.mode.value = m;
//                 mesh.material.uniforms.maxHeight.value = h;
//                 mesh.material.uniforms.hpd.value = d;
//             };
//             isReady = true;
//         }
//
//         function animate() {
//             requestAnimationFrame(animate);
//             if(isReady) {
//                 mesh.material.uniforms.time.value += 0.01;
//                 mesh.rotation.x += p.rx * p.rs; mesh.rotation.y += p.ry * p.rs; mesh.rotation.z += p.rz * p.rs;
//                 renderer.render(scene, camera);
//             }
//         }
//         init(); animate();
//     </script></body></html>"
//
//     ColumnLayout {
//         anchors.fill: parent; spacing: 0
//         WebEngineView { id: webView; Layout.fillWidth: true; Layout.fillHeight: true; backgroundColor: "black" }
//
//         Rectangle {
//             Layout.fillWidth: true; height: 200; color: "#050505"; border.color: "#1a1a1a"
//             RowLayout {
//                 anchors.fill: parent; anchors.margins: 20; spacing: 25
//                 ColumnLayout {
//                     Layout.preferredWidth: 250
//                     Label { text: "SIGNAL GENERATOR MODE"; color: "#00ffff"; font.pixelSize: 11; font.bold: true }
//                     ComboBox {
//                         id: comboMode; Layout.fillWidth: true
//                         model: ["Standard Sine", "Vortex Helix", "Fluid Warp", "Metaballs", "Stripes", "Tectonic", "Fractal fBM", "Curl Flow"]
//                         onActivated: rootWindow.requestInjection()
//                     }
//                     Label { text: "PHASE DENSITY (HPD)"; color: "#888" }
//                     Slider { id: hpdSlider; from: 0.0; to: 1.0; value: 1.0; onMoved: rootWindow.requestInjection() }
//                 }
//                 ColumnLayout {
//                     Layout.preferredWidth: 200
//                     Label { text: "PEAK AMPLITUDE"; color: "#888" }
//                     Slider { id: sliderHeight; from: 0.1; to: 2.5; value: 0.8; onMoved: rootWindow.requestInjection() }
//                     Label { text: "ANGULAR VELOCITY"; color: "#888" }
//                     Slider { id: sliderRotSpeed; from: 0.0; to: 0.1; value: 0.005; onMoved: rootWindow.requestInjection() }
//                 }
//                 ColumnLayout {
//                     Layout.preferredWidth: 180
//                     Label { text: "VECTOR BIAS (X/Y/Z)"; color: "#888" }
//                     RowLayout {
//                         TextField { id: txtX; text: "1.0"; Layout.preferredWidth: 45; onTextChanged: rootWindow.requestInjection() }
//                         TextField { id: txtY; text: "0.0"; Layout.preferredWidth: 45; onTextChanged: rootWindow.requestInjection() }
//                         TextField { id: txtZ; text: "0.0"; Layout.preferredWidth: 45; onTextChanged: rootWindow.requestInjection() }
//                     }
//                     Button {
//                         text: "COMMIT SYNC"
//                         background: Rectangle { color: parent.down ? "#00ffff" : "#111"; border.color: "#00ffff" }
//                         contentItem: Text { text: parent.text; color: parent.down ? "black" : "#00ffff"; horizontalAlignment: Text.AlignHCenter }
//                         onClicked: rootWindow.injectSettings()
//                     }
//                 }
//                 GridLayout {
//                     columns: 5; rowSpacing: 6
//                     Repeater {
//                         model: 10
//                         delegate: Rectangle {
//                             width: 32; height: 32; color: controlRow.activeKeys[index] ? hexColors[index] : "#080808"
//                             border.color: controlRow.activeKeys[index] ? "white" : "#333"; border.width: 1
//                             radius: 2
//                             Text { anchors.centerIn: parent; text: (index+1)%10; color: "#555"; font.pixelSize: 10 }
//                         }
//                     }
//                 }
//             }
//         }
//     }
//
//     Timer {
//         interval: 16; repeat: true; running: true
//         onTriggered: {
//             let lvls = controlRow.resonanceLevels;
//             for (var i = 0; i < 10; i++) {
//                 if (controlRow.activeKeys[i]) lvls[i] = Math.min(lvls[i] + 0.12, 3.0);
//                 else lvls[i] = Math.max(lvls[i] - 0.15, 0.0);
//                 webView.runJavaScript(`if(window.updateVibe) window.updateVibe(${i}, ${lvls[i]})`);
//             }
//             controlRow.resonanceLevels = lvls;
//         }
//     }
//
//     Item { id: controlRow; property var resonanceLevels: [0,0,0,0,0,0,0,0,0,0]; property var activeKeys: [false,false,false,false,false,false,false,false,false,false] }
//
//     Item {
//         id: keyboardHandler; focus: true
//         Keys.onPressed: (e) => { if (!e.isAutoRepeat) updateKey(e.text, true) }
//         Keys.onReleased: (e) => { if (!e.isAutoRepeat) updateKey(e.text, false) }
//         function updateKey(t, active) {
//             let idx = (t >= '1' && t <= '9') ? parseInt(t)-1 : (t === '0' ? 9 : -1);
//             if (idx !== -1) { let keys = controlRow.activeKeys; keys[idx] = active; controlRow.activeKeys = keys; }
//         }
//     }
// }





