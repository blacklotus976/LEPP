import QtQuick 6.5
import QtWebEngine 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5

Window {
    id: rootWindow
    width: 1280; height: 950; visible: true
    title: "Surgical Spectrum v9.2 | Optimized High-Fidelity"
    color: "#020202"

    readonly property var hexColors: ["#ff3300", "#00ffff", "#ff00ff", "#ffcc00", "#0066ff", "#33ff00", "#ff6666", "#9900ff", "#00ff99", "#ffffff"]

    function safeFloat(val) { let n = parseFloat(val); return isNaN(n) ? 0.0 : n; }

    Timer { id: autoInjectTimer; interval: 50; repeat: false; onTriggered: injectSettings() }
    function requestInjection() { autoInjectTimer.restart(); }

    function injectSettings() {
        let cmd = `window.updateSettings(${comboMode.currentIndex}, ${sliderHeight.value}, ${hpdSlider.value}, ${safeFloat(txtX.text)}, ${safeFloat(txtY.text)}, ${safeFloat(txtZ.text)}, ${sliderRotSpeed.value})`;
        webView.runJavaScript(cmd);
        keyboardHandler.forceActiveFocus();
    }

    Component.onCompleted: webView.loadHtml(htmlContent)

    property string htmlContent: "<html><head>
        <script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'></script>
        <style>body{margin:0;background:#000;overflow:hidden;}</style>
    </head><body><script>
        let scene, camera, renderer, mesh, isReady = false;
        let p = { m: 0, h: 0.35, d: 1.0, rx: 1, ry: 0, rz: 0, rs: 0.005 };

        const _VS = `
            uniform float time;
            uniform float resonance[10];
            uniform int mode;
            uniform float maxHeight;
            uniform float hpd;
            varying float vVal;
            varying float vGlow;
            varying vec3 vNormal;
            varying vec2 vUv;

            float hash(vec3 p) {
                p = fract(p * 0.3183099 + 0.1);
                p *= 17.0;
                return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
            }
            float noise(vec3 x) {
                vec3 i = floor(x); vec3 f = fract(x);
                f = f*f*(3.0-2.0*f);
                return mix(mix(mix(hash(i+vec3(0,0,0)),hash(i+vec3(1,0,0)),f.x),
                           mix(hash(i+vec3(0,1,0)),hash(i+vec3(1,1,0)),f.x),f.y),
                       mix(mix(hash(i+vec3(0,0,1)),hash(i+vec3(1,0,1)),f.x),
                           mix(hash(i+vec3(0,1,1)),hash(i+vec3(1,1,1)),f.x),f.y),f.z);
            }
            float fbm(vec3 p) {
                float v = 0.0; float a = 0.5;
                for (int i = 0; i < 4; i++) { v += a * noise(p); p *= 2.0; a *= 0.5; }
                return v;
            }

            float getNoise(vec3 p, float t) {
                if (mode == 0) return (sin(p.x + t) * 0.4 + sin(p.y * 1.1 - t) * 0.4 + sin(p.z * 1.7 + t) * 0.4 + 1.2) / 2.5;
                if (mode == 1) return fract(sin(atan(p.y, p.x) * 3.0 + length(p.xy) * 2.0 + t));
                if (mode == 2) return sin((p.x + sin(p.x + t*0.2)) * 1.5 + (p.y + sin(p.y + t*0.3)) * 1.1) * 0.3 + 0.5;
                if (mode == 3) return fract(length(sin(p + t)) * 0.5 + length(cos(p * 0.8 - t)) * 0.5);
                if (mode == 4) return fract(p.x * 0.2 + p.y * 0.2 + sin(p.z + t));
                if (mode == 5) return fract(sin(dot(floor(p * 1.5 + t*0.1), vec3(12.9, 78.2, 45.1))) * 437.5);
                if (mode == 6) return fbm(p + t * 0.2);
                if (mode == 7) return fract(sin(dot(p, vec3(1,7,3))) * (sin(t)*0.5+0.5));
                return fract(sin(p.x * 1.2 + p.y * 1.5 + t * 0.2) * 10.0);
            }

            void main() {
                vUv = uv;
                vec3 pos = position * 2.5;
                float v = getNoise(pos, time * 0.4);
                vVal = v;
                vNormal = normal;
                int id = clamp(int(floor(v * 10.0)), 0, 9);
                float res = resonance[id];
                vec3 nPos = position;

                if(res > 0.0) {
                    float target = float(id);
                    float dAccum = 0.0;
                    float steps[3] = float[3](0.04, 0.1, 0.18);
                    for(int i=0; i<3; i++) {
                        float e = steps[i];
                        if(floor(getNoise(pos + vec3(e,0,0), time*0.4)*10.0) == target) dAccum += 0.083;
                        if(floor(getNoise(pos - vec3(e,0,0), time*0.4)*10.0) == target) dAccum += 0.083;
                        if(floor(getNoise(pos + vec3(0,e,0), time*0.4)*10.0) == target) dAccum += 0.083;
                        if(floor(getNoise(pos - vec3(0,e,0), time*0.4)*10.0) == target) dAccum += 0.083;
                    }
                    float densityModifier = mix(1.0, pow(dAccum*4.0, 2.0), hpd);
                    float centerVal = (float(id) * 0.1) + 0.05;
                    float prox = clamp(1.0 - (abs(v - centerVal) / 0.05), 0.0, 1.0);

                    float h = 0.0;
                    if(mode == 5) {
                        h = res * maxHeight * densityModifier * smoothstep(0.0, 1.0, prox) * (sin(time * 10.0) * 0.1 + 0.9);
                    } else {
                        float needleProx = pow(prox, 5.0);
                        float vibration = fract(time * 45.0 + pos.x);
                        h = res * maxHeight * densityModifier * needleProx * vibration;
                    }

                    nPos += normal * h;
                    vGlow = h * 7.0;
                }
                gl_Position = projectionMatrix * modelViewMatrix * vec4(nPos, 1.0);
            }
        `;

        const _FS = `
            varying float vVal;
            varying float vGlow;
            varying vec3 vNormal;
            varying vec2 vUv;
            uniform float time;

            void main() {
                int id=clamp(int(floor(vVal*10.0)),0,9);
                vec3 c[10];
                c[0]=vec3(1,.2,0); c[1]=vec3(0,1,1); c[2]=vec3(1,0,1); c[3]=vec3(1,.8,0);
                c[4]=vec3(0,.4,1); c[5]=vec3(.2,1,.2); c[6]=vec3(1,.4,.4); c[7]=vec3(.5,0,1);
                c[8]=vec3(0,1,.6); c[9]=vec3(1,1,1);

                // SURFACE DETAILS: Lab Grid and Scanlines
                float grid = abs(sin(vUv.x * 60.0)) * abs(sin(vUv.y * 60.0));
                grid = step(0.97, grid) * 0.12;
                float scan = step(0.98, sin(vUv.y * 200.0 + time * 10.0)) * 0.05;

                // RIM LIGHT: Calibrated Fresnel (No blinding white)
                float rim = pow(1.0 - max(dot(vNormal, vec3(0,0,1)), 0.0), 4.0) * 0.25;

                vec3 base = c[id] * 0.6;
                vec3 glow = c[id] * vGlow;
                vec3 finalColor = base + glow + grid + scan + (c[id] * rim);

                gl_FragColor = vec4(finalColor, 1.0);
            }
        `;

        function init() {
            scene = new THREE.Scene();
            camera = new THREE.PerspectiveCamera(50, window.innerWidth/window.innerHeight, 0.1, 1000);
            renderer = new THREE.WebGLRenderer({antialias:true});
            renderer.setSize(window.innerWidth, window.innerHeight);
            renderer.setPixelRatio(window.devicePixelRatio > 1 ? 2 : 1);
            document.body.appendChild(renderer.domElement);

            // OPTIMIZATION: Reduced resolution from 512 to 320 for performance stability
            mesh = new THREE.Mesh(new THREE.SphereGeometry(2, 320, 320), new THREE.ShaderMaterial({
                uniforms: { time:{value:0.0}, resonance:{value:new Float32Array(10)}, mode:{value:0}, maxHeight:{value:0.35}, hpd:{value:1.0} },
                vertexShader:_VS, fragmentShader:_FS
            }));
            scene.add(mesh); camera.position.z = 7;

            window.updateVibe = (id, v) => { if(mesh) mesh.material.uniforms.resonance.value[id] = v; };
            window.updateSettings = (m, h, d, rx, ry, rz, rs) => {
                p = { m, h, d, rx, ry, rz, rs };
                mesh.material.uniforms.mode.value = m;
                mesh.material.uniforms.maxHeight.value = h;
                mesh.material.uniforms.hpd.value = d;
            };
            isReady = true;
        }

        function animate() {
            requestAnimationFrame(animate);
            if(isReady) {
                mesh.material.uniforms.time.value += 0.01;
                mesh.rotation.x += p.rx * p.rs; mesh.rotation.y += p.ry * p.rs; mesh.rotation.z += p.rz * p.rs;
                renderer.render(scene, camera);
            }
        }
        init(); animate();
    </script></body></html>"

    ColumnLayout {
        anchors.fill: parent; spacing: 0
        WebEngineView { id: webView; Layout.fillWidth: true; Layout.fillHeight: true; backgroundColor: "black" }

        Rectangle {
            Layout.fillWidth: true; height: 200; color: "#050505"; border.color: "#1a1a1a"
            RowLayout {
                anchors.fill: parent; anchors.margins: 20; spacing: 25
                ColumnLayout {
                    Layout.preferredWidth: 250
                    Label { text: "SIGNAL GENERATOR MODE"; color: "#00ffff"; font.pixelSize: 11; font.bold: true }
                    ComboBox {
                        id: comboMode; Layout.fillWidth: true
                        model: ["Standard Sine", "Vortex Helix", "Fluid Warp", "Metaballs", "Stripes", "Tectonic", "Fractal fBM", "Curl Flow"]
                        onActivated: rootWindow.requestInjection()
                    }
                    Label { text: "PHASE DENSITY (HPD)"; color: "#888" }
                    Slider { id: hpdSlider; from: 0.0; to: 1.0; value: 1.0; onMoved: rootWindow.requestInjection() }
                }
                ColumnLayout {
                    Layout.preferredWidth: 200
                    Label { text: "PEAK AMPLITUDE"; color: "#888" }
                    Slider { id: sliderHeight; from: 0.1; to: 2.5; value: 0.8; onMoved: rootWindow.requestInjection() }
                    Label { text: "ANGULAR VELOCITY"; color: "#888" }
                    Slider { id: sliderRotSpeed; from: 0.0; to: 0.1; value: 0.005; onMoved: rootWindow.requestInjection() }
                }
                ColumnLayout {
                    Layout.preferredWidth: 180
                    Label { text: "VECTOR BIAS (X/Y/Z)"; color: "#888" }
                    RowLayout {
                        TextField { id: txtX; text: "1.0"; Layout.preferredWidth: 45; onTextChanged: rootWindow.requestInjection() }
                        TextField { id: txtY; text: "0.0"; Layout.preferredWidth: 45; onTextChanged: rootWindow.requestInjection() }
                        TextField { id: txtZ; text: "0.0"; Layout.preferredWidth: 45; onTextChanged: rootWindow.requestInjection() }
                    }
                    Button {
                        text: "COMMIT SYNC"
                        background: Rectangle { color: parent.down ? "#00ffff" : "#111"; border.color: "#00ffff" }
                        contentItem: Text { text: parent.text; color: parent.down ? "black" : "#00ffff"; horizontalAlignment: Text.AlignHCenter }
                        onClicked: rootWindow.injectSettings()
                    }
                }
                GridLayout {
                    columns: 5; rowSpacing: 6
                    Repeater {
                        model: 10
                        delegate: Rectangle {
                            width: 32; height: 32; color: controlRow.activeKeys[index] ? hexColors[index] : "#080808"
                            border.color: controlRow.activeKeys[index] ? "white" : "#333"; border.width: 1
                            radius: 2
                            Text { anchors.centerIn: parent; text: (index+1)%10; color: "#555"; font.pixelSize: 10 }
                        }
                    }
                }
            }
        }
    }

    Timer {
        interval: 16; repeat: true; running: true
        onTriggered: {
            let lvls = controlRow.resonanceLevels;
            for (var i = 0; i < 10; i++) {
                if (controlRow.activeKeys[i]) lvls[i] = Math.min(lvls[i] + 0.12, 3.0);
                else lvls[i] = Math.max(lvls[i] - 0.15, 0.0);
                webView.runJavaScript(`if(window.updateVibe) window.updateVibe(${i}, ${lvls[i]})`);
            }
            controlRow.resonanceLevels = lvls;
        }
    }

    Item { id: controlRow; property var resonanceLevels: [0,0,0,0,0,0,0,0,0,0]; property var activeKeys: [false,false,false,false,false,false,false,false,false,false] }

    Item {
        id: keyboardHandler; focus: true
        Keys.onPressed: (e) => { if (!e.isAutoRepeat) updateKey(e.text, true) }
        Keys.onReleased: (e) => { if (!e.isAutoRepeat) updateKey(e.text, false) }
        function updateKey(t, active) {
            let idx = (t >= '1' && t <= '9') ? parseInt(t)-1 : (t === '0' ? 9 : -1);
            if (idx !== -1) { let keys = controlRow.activeKeys; keys[idx] = active; controlRow.activeKeys = keys; }
        }
    }
}