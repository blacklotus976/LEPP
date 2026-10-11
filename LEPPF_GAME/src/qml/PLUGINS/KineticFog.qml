import QtQuick 6.5
import QtQuick.Controls 6.5
import QtWebEngine 6.5
import "../PLUGIN_INTERFACES"

// ─────────────────────────────────────────────────────────────────────────────
//  Kinetic Fog  (plugin port of temp.qml — Quad-Core Kinetic Fog)
//  HTML / GPU physics 1-to-1 identical to the original.
//  Changes only:
//    · maxKEYSJS 20 → 88  (one shield sphere per piano key)
//    · Keyboard 1-9/0 bitmask → direct setShield(keyIndex, state) per note event
//    · Space key mode toggle → QML Push/Pull button
//    · Window → Plugin2DInterface
// ─────────────────────────────────────────────────────────────────────────────

Plugin2DInterface {
    id: root
    pluginName: "Kinetic Fog"
    bgColor: "black"

    property bool pageReady:      false
    property bool isPullMode:     false
    property bool isOpenWorld:    false
    property bool shieldsVisible: true
    property int  maxKEYS:        88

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
        // Direct 1-to-1: each of the 88 piano keys → its own Fibonacci shield sphere
        view.runJavaScript("setShield(" + info.keyIndex + "," + (isPressed ? "true" : "false") + ")")
    }

    function updatePhysics() {
        if (pageReady) view.runJavaScript(`setPhysics(${fSlider.val}, ${sSlider.val}, ${wSlider.val}, ${pSlider.val})`)
    }
    function updateMode() {
        if (pageReady) view.runJavaScript(`setMode(${root.isPullMode})`)
    }

    // ── WebEngine view ───────────────────────────────────────────────────────
    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "black"
        settings.javascriptEnabled: true
        settings.focusOnNavigationEnabled: false
        onJavaScriptConsoleMessage: (level, message, lineNumber, sourceID) => {
            console.log("JS LOG [" + lineNumber + "]: " + message)
        }
        onLoadingChanged: (loadRequest) => {
            if (loadRequest.status === WebEngineView.LoadSucceededStatus) {
                root.pageReady = true
                root.updatePhysics()
            }
        }
        // Base URL allows local three.min.js lookup (falls back to CDN on miss)
        Component.onCompleted: loadHtml(htmlContent, Qt.resolvedUrl("."))

        // ── HTML — double-quoted so inner JS template literals work unchanged ─
        property string htmlContent: "
<!DOCTYPE html>
<html>
<head>
    <style>
        body { margin: 0; overflow: hidden; background: #000; font-family: sans-serif; }
        canvas { position: fixed; top: 0; left: 0; }
        #error-msg {
            display: none; color: white; position: absolute; top: 50%; width: 100%;
            text-align: center; transform: translateY(-50%);
        }
    </style>

    <script>
        function logMsg(m) { console.log('[ENGINE CHECK] ' + m); }

        function injectScript(src, nextStep, successMsg) {
            var s = document.createElement('script');
            s.src = src;
            s.onload = function() {
                logMsg(successMsg);
                if (window.startEngine) window.startEngine();
            };
            s.onerror = nextStep;
            document.head.appendChild(s);
        }

        function tryCDN() {
            logMsg('Checking CDN...');
            injectScript(
                'https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js',
                function() {
                    logMsg('All loads failed.');
                    document.getElementById('error-msg').style.display = 'block';
                },
                'CDN Success'
            );
        }

        function tryParent() {
            logMsg('Checking parent folder...');
            injectScript('../three.min.js', tryCDN, 'Parent folder Success');
        }

        window.addEventListener('load', function() {
            logMsg('Checking local folder...');
            var basePath = window.location.href.substring(0, window.location.href.lastIndexOf('/') + 1);
            injectScript(basePath + 'three.min.js', tryParent, 'Local folder Success');
        });
    </script>
</head>
<body>
    <div id='error-msg'>
        <h1 style='color: #ff4444;'>FATAL ERROR</h1>
        <p>Engine (three.min.js) not found in local folders and no internet available.</p>
    </div>

    <script>
        window.startEngine = function() {
            if (typeof THREE === 'undefined') return;

            logMsg('Engine ready. Initializing GPU...');

            const WIDTH = 1024;
            const maxKEYSJS = 88;
            window.friction     = 0.995;
            window.spinPower    = 100;
            window.wallBounce   = 0.8;
            window.initialPush  = 0.35;

            window.setPhysics  = (f, s, w, p) => { window.friction = f; window.spinPower = s; window.wallBounce = w; window.initialPush = p; };
            window.setMode     = (isPull) => { pullModeActive = isPull; };
            window.setOpenWorld= (state)  => { openWorldActive = state; };

            // ── Inline GPUComputationRenderer ────────────────────────────────
            var GPUComputationRenderer = function(sizeX, sizeY, renderer) {
                this.variables = [];
                var scene  = new THREE.Scene();
                var camera = new THREE.Camera();
                camera.position.z = 1;
                var mesh = new THREE.Mesh(new THREE.PlaneGeometry(2, 2));
                scene.add(mesh);

                this.addVariable = function(name, shader) {
                    const gl       = renderer.getContext();
                    const hasFloat = !!gl.getExtension('OES_texture_float');
                    const type     = hasFloat ? THREE.FloatType : THREE.HalfFloatType;

                    var material = new THREE.ShaderMaterial({
                        uniforms: {
                            texturePosition: { value: null },
                            textureVelocity: { value: null },
                            uSpheres:    { value: new Array(maxKEYSJS).fill(0).map(()=>new THREE.Vector3()) },
                            uActive:     { value: new Float32Array(maxKEYSJS) },
                            uPulls:      { value: new Float32Array(maxKEYSJS) },
                            uFriction:   { value: 0.995 },
                            uPushForces: { value: new Float32Array(maxKEYSJS).fill(0.35) },
                            uPullMode:   { value: false },
                            uOpenWorld:  { value: false }
                        },
                        vertexShader:   'varying vec2 vUv; void main() { vUv = uv; gl_Position = vec4(position, 1.0); }',
                        fragmentShader: shader
                    });

                    var variable = { name: name, material: material, renderTargets: [], currentRT: 0 };
                    for (let i = 0; i < 2; i++) {
                        variable.renderTargets[i] = new THREE.WebGLRenderTarget(sizeX, sizeY, {
                            type: type, format: THREE.RGBAFormat,
                            minFilter: THREE.NearestFilter, magFilter: THREE.NearestFilter
                        });
                    }
                    this.variables.push(variable);
                    return variable;
                };

                this.init = function() { console.log('GPU: Float32 Ping-Pong Ready.'); };

                this.compute = function() {
                    const posVar = this.variables.find(x => x.name === 'texturePosition');
                    const velVar = this.variables.find(x => x.name === 'textureVelocity');
                    this.variables.forEach(v => {
                        v.material.uniforms.texturePosition.value = posVar.renderTargets[posVar.currentRT].texture;
                        v.material.uniforms.textureVelocity.value = velVar.renderTargets[velVar.currentRT].texture;
                        v.currentRT = 1 - v.currentRT;
                        renderer.setRenderTarget(v.renderTargets[v.currentRT]);
                        mesh.material = v.material;
                        renderer.render(scene, camera);
                    });
                    renderer.setRenderTarget(null);
                };
            };

            // ── Shaders ──────────────────────────────────────────────────────
            const velShader = `
                uniform sampler2D texturePosition;
                uniform sampler2D textureVelocity;
                uniform vec3  uSpheres[${maxKEYSJS}];
                uniform float uActive[${maxKEYSJS}];
                uniform float uPulls[${maxKEYSJS}];
                uniform float uFriction;
                uniform float uPushForces[${maxKEYSJS}];
                uniform bool  uPullMode, uOpenWorld;
                varying vec2 vUv;
                void main() {
                    vec3 pos = texture2D(texturePosition, vUv).xyz;
                    vec3 vel = texture2D(textureVelocity, vUv).xyz;
                    if (!uOpenWorld && length(pos) > 12.0) {
                        vec3 normal = normalize(pos);
                        vel = reflect(vel, normal) * 0.5;
                    }
                    for(int i = 0; i < ${maxKEYSJS}; i++) {
                        if (uActive[i] < 0.5) continue;
                        vec3  sPos = uSpheres[i];
                        vec3  dir  = pos - sPos;
                        float d    = length(dir);
                        if (d < 0.001) d = 0.001;
                        vec3 n = dir / d;
                        if (uPullMode) {
                            vel -= n * (uPulls[i] / (d * 0.4 + 0.1));
                        } else if (d < 1.65) {
                            vel += n * uPushForces[i];
                        }
                    }
                    vel *= uFriction;
                    gl_FragColor = vec4(vel, 1.0);
                }
            `;

            const posShader = `
                uniform sampler2D texturePosition;
                uniform sampler2D textureVelocity;
                uniform bool uOpenWorld;
                varying vec2 vUv;
                float rand(vec2 co){ return fract(sin(dot(co, vec2(12.9898, 78.233))) * 43758.5453); }
                void main() {
                    vec3 pos = texture2D(texturePosition, vUv).xyz;
                    vec3 vel = texture2D(textureVelocity, vUv).xyz;
                    if(length(pos) < 0.01) {
                        vec3  randDir = vec3(rand(vUv)-0.5, rand(vUv+0.1)-0.5, rand(vUv+0.2)-0.5);
                        vec3  unitDir = normalize(randDir);
                        float dist    = pow(rand(vUv + 0.3), 0.333) * 12.0;
                        pos = unitDir * dist;
                    }
                    pos += vel;
                    if (!uOpenWorld && length(pos) > 12.0) {
                        pos = normalize(pos) * 11.9;
                    }
                    gl_FragColor = vec4(pos, 1.0);
                }
            `;

            // ── Scene setup ──────────────────────────────────────────────────
            window.spherePositions = [];
            window.shields         = [];
            window.activeStates    = new Array(maxKEYSJS).fill(false);
            window.pullForces      = new Array(maxKEYSJS).fill(0.02);
            window.pushForces      = new Array(maxKEYSJS).fill(0.35);
            let pullModeActive  = false;
            let openWorldActive = false;
            let fieldsVisible   = true;

            const scene    = new THREE.Scene();
            const camera   = new THREE.PerspectiveCamera(75, window.innerWidth/window.innerHeight, 0.1, 1000);
            const renderer = new THREE.WebGLRenderer({ antialias: false });
            const gl       = renderer.getContext();
            if (!gl.getExtension('OES_texture_float')) {
                console.error('Float textures not supported! Falling back to Half-Float.');
                gl.getExtension('OES_texture_half_float');
            }
            gl.getExtension('OES_texture_float_linear');
            renderer.setSize(window.innerWidth, window.innerHeight);
            document.body.appendChild(renderer.domElement);
            renderer.domElement.style.cssText = 'position:fixed;top:0;left:0;';

            const mainGroup = new THREE.Group();
            scene.add(mainGroup);

            // ── Sphere layout generators ─────────────────────────────────────
            window.setFieldVisibility = (state) => {
                fieldsVisible = state;
                window.shields.forEach(s => { s.visible = state; });
            };

            window.genSymmetric = (scale) => {
                let pts  = [];
                if (maxKEYSJS % 2 !== 0) pts.push({x:0, y:0, z:0});
                const dirs = [[1,0,0],[0,1,0],[0,0,1],[1,1,1],[1,1,0],[0,1,1],[1,0,1]];
                let i = 0;
                while(pts.length < maxKEYSJS) {
                    let d = dirs[i % dirs.length];
                    let m = 1 + Math.floor(i / dirs.length) * 0.8;
                    pts.push({x: d[0]*m*scale, y: d[1]*m*scale, z: d[2]*m*scale});
                    if (pts.length < maxKEYSJS)
                        pts.push({x: -d[0]*m*scale, y: -d[1]*m*scale, z: -d[2]*m*scale});
                    i++;
                }
                return pts;
            };

            window.genFibonacci = (scale) => {
                let pts = [];
                const phi = Math.PI * (3 - Math.sqrt(5));
                for (let i = 0; i < maxKEYSJS; i++) {
                    let y = 1 - (i / (maxKEYSJS - 1)) * 2;
                    let r = Math.sqrt(1 - y * y);
                    let t = phi * i;
                    pts.push({ x: Math.cos(t)*r*scale, y: y*scale, z: Math.sin(t)*r*scale });
                }
                return pts;
            };

            window.updateAllShields = (mask) => {
                for(let i = 0; i < maxKEYSJS; i++) {
                    let isPressed = (mask & (1 << i)) !== 0;
                    window.activeStates[i] = isPressed;
                    if(window.shields[i]) {
                        window.shields[i].material.opacity = isPressed ? 0.6 : 0.05;
                        window.shields[i].material.color.setHex(isPressed ? (pullModeActive ? 0xaa00ff : 0x00ff88) : 0x00ffff);
                        window.shields[i].visible = fieldsVisible;
                    }
                }
            };

            window.updateLayout = (type) => {
                window.shields.forEach(s => mainGroup.remove(s));
                window.shields = [];
                window.spherePositions = (type === 'fibo') ? genFibonacci(6) : genSymmetric(6);
                renderShields();
            };

            window.setCustomLayout = (pts) => {
                window.shields.forEach(s => mainGroup.remove(s));
                window.shields = [];
                window.spherePositions = pts;
                renderShields();
                console.log(\"--- CUSTOM LAYOUT APPLIED ---\");
            };

            function renderShields() {
                window.spherePositions.forEach((pos, index) => {
                    const geom = new THREE.SphereGeometry(1.5, 16, 16);
                    const mat  = new THREE.MeshBasicMaterial({
                        color: 0x00ffff, wireframe: true, transparent: true, opacity: 0.05
                    });
                    const mesh = new THREE.Mesh(geom, mat);
                    mesh.position.set(pos.x, pos.y, pos.z);
                    mesh.visible = fieldsVisible;
                    mainGroup.add(mesh);
                    window.shields.push(mesh);
                });
            }

            window.setPhysics  = (f, s, w, p) => { window.friction = f; window.spinPower = s; window.wallBounce = w; window.initialPush = p; };
            window.setMode     = (isPull) => { pullModeActive = isPull; };
            window.setOpenWorld= (state)  => { openWorldActive = state; };

            // ── setShield: direct per-key activation (replaces bitmask) ──────
            window.setShield = (index, state) => {
                if (index < 0 || index >= maxKEYSJS) return;
                window.activeStates[index] = state;
                if (window.shields[index]) {
                    window.shields[index].material.opacity = state ? 0.6 : 0.05;
                    window.shields[index].material.color.setHex(state ? (pullModeActive ? 0xff00ff : 0xffffff) : 0x00ffff);
                }
            };

            window.setPullMapping = (mode) => {
                if (mode === 'default') {
                    window.pullForces.fill(0.02);
                } else if (mode === 'frequencies') {
                    for(let i=0; i<maxKEYSJS; i++)
                        window.pullForces[i] = 0.01 * Math.pow(2, i / 5);
                }
                console.log(\"Pull Forces Updated:\", window.pullForces);
            };
            window.setCustomPulls = (forces) => { window.pullForces = forces; };
            window.getPullValue   = (index)  => (window.pullForces[index] !== undefined) ? window.pullForces[index] : 0.02;

            window.setPushMapping = (mode) => {
                if (mode === 'default') {
                    window.pushForces.fill(window.initialPush || 0.35);
                } else if (mode === 'frequencies') {
                    for(let i=0; i<maxKEYSJS; i++) {
                        let base = window.initialPush || 0.35;
                        window.pushForces[i] = base * Math.pow(2, i / maxKEYSJS);
                    }
                }
            };
            window.setCustomPush  = (forces) => { window.pushForces = forces; };
            window.getPushValue   = (index)  => (window.pushForces[index] !== undefined) ? window.pushForces[index] : 0.35;

            // ── Visual points (GPU readback) ──────────────────────────────────
            const geometry = new THREE.BufferGeometry();
            const uvs = new Float32Array(WIDTH * WIDTH * 2);
            for (let i = 0; i < WIDTH * WIDTH; i++) {
                uvs[i*2]   = (i % WIDTH) / WIDTH;
                uvs[i*2+1] = Math.floor(i / WIDTH) / WIDTH;
            }
            geometry.setAttribute('position', new THREE.BufferAttribute(new Float32Array(WIDTH * WIDTH * 3), 3));
            geometry.setAttribute('uv',       new THREE.BufferAttribute(uvs, 2));

            const pointsMat = new THREE.ShaderMaterial({
                uniforms: {
                    texturePosition: { value: null },
                    uWidth:          { value: 512.0 }
                },
                vertexShader: `
                    varying vec2 vUv;
                    uniform sampler2D texturePosition;
                    uniform float uWidth;
                    void main() {
                        float id       = float(gl_VertexID);
                        vec2 customUv  = vec2(mod(id, uWidth) / uWidth, floor(id / uWidth) / uWidth);
                        vec4 texData   = texture2D(texturePosition, customUv);
                        vec3 pos       = texData.xyz;
                        if(length(pos) < 0.001) pos = vec3(customUv.x - 0.5, customUv.y - 0.5, 0.0) * 2.0;
                        gl_PointSize   = 1.5;
                        gl_Position    = projectionMatrix * modelViewMatrix * vec4(pos, 1.0);
                    }
                `,
                fragmentShader: `
                    void main() { gl_FragColor = vec4(0.0, 0.8, 1.0, 0.5); }
                `,
                depthTest: false, blending: THREE.AdditiveBlending,
                transparent: true, depthWrite: false
            });

            const points = new THREE.Points(geometry, pointsMat);
            mainGroup.add(points);

            let count = 300000;
            window.initParticles = (newCount) => {
                count = Math.min(Math.floor(newCount), WIDTH * WIDTH);
                geometry.setDrawRange(0, count);
                console.log('Active GPU Particles: ' + count);
            };

            // ── Mouse drag rotation ───────────────────────────────────────────
            let isDragging = false, prevMouse = {x:0, y:0};
            document.addEventListener('mousedown', (e) => { isDragging = true; prevMouse.x = e.clientX; prevMouse.y = e.clientY; });
            document.addEventListener('mouseup',   ()  => { isDragging = false; });
            document.addEventListener('mousemove', (e) => {
                if (isDragging) {
                    mainGroup.rotation.y += (e.clientX - prevMouse.x) * 0.005;
                    mainGroup.rotation.x += (e.clientY - prevMouse.y) * 0.005;
                    prevMouse.x = e.clientX; prevMouse.y = e.clientY;
                }
            });
            document.addEventListener('wheel', (e) => {
                camera.position.z = Math.min(Math.max(camera.position.z + e.deltaY * 0.01, 5), 50);
            });

            // ── GPU compute init ──────────────────────────────────────────────
            const gpu  = new GPUComputationRenderer(WIDTH, WIDTH, renderer);
            const vVar = gpu.addVariable('textureVelocity', velShader);
            const pVar = gpu.addVariable('texturePosition', posShader);
            vVar.material.uniforms.uActive.value  = new Float32Array(maxKEYSJS).fill(0.0);
            vVar.material.uniforms.uPulls.value   = new Float32Array(maxKEYSJS).fill(0.02);
            vVar.material.uniforms.uFriction.value = window.friction;
            gpu.variables = [vVar, pVar];
            gpu.init();

            // ── Initial layout and particle count ────────────────────────────
            window.updateLayout('sync');
            camera.position.z = 18;
            window.initParticles(300000);

            // ── Animate ───────────────────────────────────────────────────────
            function animate() {
                requestAnimationFrame(animate);
                gpu.variables.forEach(v => {
                    v.material.uniforms.uOpenWorld.value = openWorldActive;
                    window.spherePositions.forEach((p, i) => {
                        if (i < maxKEYSJS) v.material.uniforms.uSpheres.value[i].set(p.x, p.y, p.z);
                    });
                    for(let i=0; i<maxKEYSJS; i++)
                        v.material.uniforms.uActive.value[i] = window.activeStates[i] ? 1.0 : 0.0;
                    v.material.uniforms.uPushForces.value.set(window.pushForces);
                    v.material.uniforms.uPulls.value.set(window.pullForces);
                    v.material.uniforms.uFriction.value  = window.friction;
                    v.material.uniforms.uPullMode.value   = pullModeActive;
                });
                gpu.compute();
                const posVar = gpu.variables.find(v => v.name === 'texturePosition');
                if (posVar) points.material.uniforms.texturePosition.value = posVar.renderTargets[posVar.currentRT].texture;
                renderer.render(scene, camera);
            }
            animate();
        };
    </script>
</body>
</html>
"
    }

    // ── Push/Pull mode toggle (replaces Space key) ───────────────────────
    Button {
        text: root.isPullMode ? "MODE: PULL" : "MODE: PUSH"
        palette.button: root.isPullMode ? "#aa00ff" : "#ffffff"
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.margins: 10
        z: 10
        onClicked: { root.isPullMode = !root.isPullMode; root.updateMode() }
    }

    // ── Settings button ──────────────────────────────────────────────────
    Button {
        text: "⚙ Settings"
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 10
        z: 10
        onClicked: settingsPopup.open()
    }

    // ── Custom coordinates popup ─────────────────────────────────────────
    Popup {
        id: customCoordsPopup
        anchors.centerIn: parent
        width: 440; height: 550; modal: true; focus: true
        background: Rectangle { color: "#F0050505"; border.color: "#00ffff"; radius: 10 }

        onOpened: {
            view.runJavaScript("window.spherePositions", (result) => {
                if (result) {
                    for (let i = 0; i < result.length; i++) {
                        let item = coordRepeater.itemAt(i)
                        if (item) {
                            item.valX = result[i].x.toFixed(2)
                            item.valY = result[i].y.toFixed(2)
                            item.valZ = result[i].z.toFixed(2)
                        }
                    }
                }
            })
        }

        Column {
            anchors.fill: parent; anchors.margins: 15; spacing: 10
            Text { text: "Manual Coordinate Entry"; color: "white"; font.bold: true }

            ScrollView {
                width: parent.width; height: 420; clip: true
                ScrollBar.vertical.policy: ScrollBar.AlwaysOn
                Column {
                    spacing: 5; width: parent.width - 20
                    Repeater {
                        id: coordRepeater
                        model: root.maxKEYS
                        delegate: Row {
                            spacing: 10
                            property alias valX: inX.text
                            property alias valY: inY.text
                            property alias valZ: inZ.text
                            Text { text: "Sph " + index; color: "#888"; width: 45; verticalAlignment: Text.AlignVCenter }
                            TextField { id: inX; width: 85; color: "cyan"; background: Rectangle { color: "#222" } selectByMouse: true }
                            TextField { id: inY; width: 85; color: "cyan"; background: Rectangle { color: "#222" } selectByMouse: true }
                            TextField { id: inZ; width: 85; color: "cyan"; background: Rectangle { color: "#222" } selectByMouse: true }
                        }
                    }
                }
            }

            Row {
                spacing: 20; anchors.horizontalCenter: parent.horizontalCenter
                Button {
                    text: "APPLY"; width: 150
                    onClicked: {
                        let pts = []
                        for(let i=0; i < root.maxKEYS; i++) {
                            let row = coordRepeater.itemAt(i)
                            pts.push({ x: parseFloat(row.valX||0), y: parseFloat(row.valY||0), z: parseFloat(row.valZ||0) })
                        }
                        view.runJavaScript(`setCustomLayout(${JSON.stringify(pts)})`)
                        customCoordsPopup.close()
                    }
                }
                Button { text: "CANCEL"; width: 150; onClicked: customCoordsPopup.close() }
            }
        }
    }

    // ── Custom pull strengths popup ──────────────────────────────────────
    Popup {
        id: customPullPopup
        anchors.centerIn: parent
        width: 300; height: 500; modal: true; focus: true
        background: Rectangle { color: "#F0050505"; border.color: "#aa00ff"; radius: 10 }

        onOpened: {
            view.runJavaScript("window.pullForces", (result) => {
                if (result) {
                    for (let i = 0; i < result.length; i++) {
                        let item = pullRepeater.itemAt(i)
                        if (item) item.pullVal = result[i].toFixed(4)
                    }
                }
            })
        }

        Column {
            anchors.fill: parent; anchors.margins: 15; spacing: 10
            Text { text: "Manual Pull Strengths"; color: "white"; font.bold: true }
            ScrollView {
                width: parent.width; height: 380; clip: true
                Column {
                    spacing: 5; width: parent.width - 10
                    Repeater {
                        id: pullRepeater
                        model: root.maxKEYS
                        delegate: Row {
                            spacing: 10
                            property alias pullVal: inP.text
                            Text { text: "Sph " + index; color: "#888"; width: 50; verticalAlignment: Text.AlignVCenter }
                            TextField { id: inP; width: 100; color: "#aa00ff"; background: Rectangle { color: "#111" } selectByMouse: true }
                        }
                    }
                }
            }
            Button {
                text: "APPLY PULLS"; width: parent.width
                onClicked: {
                    let forces = []
                    for(let i=0; i < root.maxKEYS; i++)
                        forces.push(parseFloat(pullRepeater.itemAt(i).pullVal || 0.02))
                    view.runJavaScript(`setCustomPulls(${JSON.stringify(forces)})`)
                    customPullPopup.close()
                }
            }
        }
    }

    // ── Custom push strengths popup ──────────────────────────────────────
    Popup {
        id: customPushPopup
        anchors.centerIn: parent
        width: 300; height: 500; modal: true; focus: true
        background: Rectangle { color: "#F0050505"; border.color: "#00ff88"; radius: 10 }

        onOpened: {
            view.runJavaScript("window.pushForces", (result) => {
                if (result) {
                    for (let i = 0; i < result.length; i++) {
                        let item = pushRepeater.itemAt(i)
                        if (item) item.pushVal = result[i].toFixed(4)
                    }
                }
            })
        }

        Column {
            anchors.fill: parent; anchors.margins: 15; spacing: 10
            Text { text: "Manual Push Strengths"; color: "white"; font.bold: true }
            ScrollView {
                width: parent.width; height: 380; clip: true
                Column {
                    spacing: 5; width: parent.width - 10
                    Repeater {
                        id: pushRepeater
                        model: root.maxKEYS
                        delegate: Row {
                            spacing: 10
                            property alias pushVal: inP.text
                            Text { text: "Sph " + index; color: "#888"; width: 50; verticalAlignment: Text.AlignVCenter }
                            TextField { id: inP; width: 100; color: "#00ff88"; background: Rectangle { color: "#111" } selectByMouse: true }
                        }
                    }
                }
            }
            Button {
                text: "APPLY PUSHES"; width: parent.width
                onClicked: {
                    let forces = []
                    for(let i=0; i < root.maxKEYS; i++)
                        forces.push(parseFloat(pushRepeater.itemAt(i).pushVal || 0.35))
                    view.runJavaScript(`setCustomPush(${JSON.stringify(forces)})`)
                    customPushPopup.close()
                }
            }
        }
    }

    // ── Main settings popup ──────────────────────────────────────────────
    Popup {
        id: settingsPopup
        x: parent.width - width - 10; y: 60
        width: 420; height: 530
        modal: true; focus: true
        background: Rectangle { color: "#CC000000"; border.color: "#00ffff"; radius: 10 }

        Column {
            anchors.fill: parent; anchors.margins: 20; spacing: 15

            Text { text: "Physics & System Settings"; color: "white"; font.bold: true; font.pixelSize: 18 }

            SliderRow { id: countSlider; label: "Particles";      val: 300000; min: 50000;  max: 1000000; isInteger: true; onUpdate: { if(root.pageReady) view.runJavaScript(`initParticles(${Math.floor(val)})`) } }
            SliderRow { id: fSlider;     label: "Air Thinness";   val: 0.995;  min: 0.98;   max: 0.999;   onUpdate: root.updatePhysics() }
            SliderRow { id: pSlider;     label: "Pulse Power";    val: 0.35;   min: 0.01;   max: 3.0;     onUpdate: root.updatePhysics() }
            SliderRow { id: sSlider;     label: "Spin Force";     val: 100;    min: 1;       max: 500;     onUpdate: root.updatePhysics() }
            SliderRow { id: wSlider;     label: "Wall Bounciness";val: 0.8;    min: 0.1;    max: 1.0;     onUpdate: root.updatePhysics() }

            Button {
                text: root.isOpenWorld ? "WORLD: OPEN" : "WORLD: BOXED"
                width: parent.width
                onClicked: { root.isOpenWorld = !root.isOpenWorld; view.runJavaScript(`setOpenWorld(${root.isOpenWorld})`) }
            }

            Button {
                text: root.shieldsVisible ? "FIELD SPHERES: SHOWN" : "FIELD SPHERES: HIDDEN"
                width: parent.width
                onClicked: { root.shieldsVisible = !root.shieldsVisible; view.runJavaScript(`setFieldVisibility(${root.shieldsVisible})`) }
            }

            ComboBox {
                width: parent.width
                model: ["Symmetrical", "Fibonacci", "Custom"]
                onActivated: (index) => {
                    if (index === 2) { customCoordsPopup.open() }
                    else             { view.runJavaScript(`updateLayout('${index === 0 ? 'sync' : 'fibo'}')`) }
                }
            }

            Text { text: "Pull Interaction Mapping"; color: "white"; font.bold: true; font.pixelSize: 14 }
            ComboBox {
                width: parent.width
                model: ["Default (Uniform)", "Frequencies (2^n)", "Custom Forces"]
                onActivated: (index) => {
                    if      (index === 0) view.runJavaScript("setPullMapping('default')")
                    else if (index === 1) view.runJavaScript("setPullMapping('frequencies')")
                    else                  customPullPopup.open()
                }
            }

            Text { text: "Push Interaction Mapping"; color: "white"; font.bold: true; font.pixelSize: 14 }
            ComboBox {
                width: parent.width
                model: ["Default (Uniform)", "Frequencies (2^n)", "Custom Forces"]
                onActivated: (index) => {
                    if      (index === 0) view.runJavaScript("setPushMapping('default')")
                    else if (index === 1) view.runJavaScript("setPushMapping('frequencies')")
                    else                  customPushPopup.open()
                }
            }

            Button { text: "Close"; width: parent.width; onClicked: settingsPopup.close() }
        }
    }

    // ── SliderRow component ──────────────────────────────────────────────
    component SliderRow : Row {
        property alias label: lbl.text
        property alias val:   sld.value
        property alias min:   sld.from
        property alias max:   sld.to
        property bool isInteger: false
        signal update()
        spacing: 20

        Text    { id: lbl; color: "white"; width: 130; verticalAlignment: Text.AlignVCenter }
        Slider  {
            id: sld; width: 200; stepSize: isInteger ? 50000 : 0.0001
            onMoved: { if (root.pageReady) parent.update() }
        }
        Text    { text: isInteger ? sld.value.toFixed(0) : sld.value.toFixed(4); color: "#00ffff"; width: 80 }
    }
}
