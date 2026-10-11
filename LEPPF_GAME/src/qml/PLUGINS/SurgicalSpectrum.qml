import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtWebEngine 6.5
import "../PLUGIN_INTERFACES"

// ─────────────────────────────────────────────────────────────────────────────
//  Surgical Spectrum  (plugin port of Surgical Spectrum v9.2)
//  Colour model: 12 pitch-class colours (C–B), same note across octaves shares
//  a colour.  D3 and D4 both light up the same "D" band.  All 8 noise modes
//  kept.  All settings in top-right popup.
// ─────────────────────────────────────────────────────────────────────────────

Plugin2DInterface {
    id: root
    pluginName: "Surgical Spectrum"
    bgColor: "#020202"

    property bool pageReady:       false
    property var  resonanceLevels: new Array(12).fill(0.0)
    property var  activeKeys:      new Array(12).fill(false)

    // ── note name → {pc 0-11, keyIndex 0-87} ────────────────────────────────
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

    // Keyed by pitch class (0-11) so every octave of the same note lights the
    // same colour band.
    function onNoteEvent(note, isPressed) {
        if (!pageReady) return
        var info = noteToInfo(note)
        if (!info) return
        var keys = root.activeKeys.slice()
        keys[info.pc] = isPressed
        root.activeKeys = keys
    }

    // ── settings injection ───────────────────────────────────────────────────
    function injectSettings() {
        if (!pageReady) return
        var rx = parseFloat(txtX.text) || 0.0
        var ry = parseFloat(txtY.text) || 0.0
        var rz = parseFloat(txtZ.text) || 0.0
        view.runJavaScript(
            "window.updateSettings(" + comboMode.currentIndex + "," +
            sliderHeight.value + "," + hpdSlider.value + "," +
            rx + "," + ry + "," + rz + "," + sliderRotSpeed.value + ")"
        )
    }

    Timer { id: autoInjectTimer; interval: 50; repeat: false; onTriggered: root.injectSettings() }

    // ── resonance envelope tick (16 ms) ──────────────────────────────────────
    Timer {
        interval: 16; repeat: true; running: root.pageReady
        onTriggered: {
            var lvls  = root.resonanceLevels.slice()
            var keys  = root.activeKeys
            var dirty = false
            for (var i = 0; i < 12; i++) {
                var cur = lvls[i]
                var nxt = keys[i] ? Math.min(cur + 0.12, 3.0) : Math.max(cur - 0.15, 0.0)
                if (nxt !== cur) { lvls[i] = nxt; dirty = true }
            }
            if (dirty) {
                root.resonanceLevels = lvls
                // send all 12 individually (same pattern as original updateVibe)
                for (var j = 0; j < 12; j++) {
                    view.runJavaScript("if(window.updateVibe) window.updateVibe(" + j + "," + lvls[j] + ")")
                }
            }
        }
    }

    // ── WebEngine ────────────────────────────────────────────────────────────
    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "#020202"
        settings.javascriptEnabled: true
        Component.onCompleted: loadHtml(htmlContent, Qt.resolvedUrl("."))
        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus) {
                root.pageReady = true
                // Delay so Popup children (sliders / textfields) are guaranteed
                // to be fully initialised before we read their values.
                // Matches temp.qml behaviour: JS defaults drive initial rotation;
                // QML settings are pushed shortly after.
                autoInjectTimer.restart()
            }
        }

        // Double-quoted outer string so inner JS backtick template literals work.
        property string htmlContent: "<html><head>
    <script src='three.min.js'></script>
    <script src='../three.min.js'></script>
    <script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'></script>
    <style>body{margin:0;background:#000;overflow:hidden;width:100vw;height:100vh;}</style>
</head><body><script>
    let scene, camera, renderer, mesh, isReady = false;
    // Defaults match temp.qml exactly — sphere spins from frame 1 even before
    // any QML inject arrives.
    let p = { m: 0, h: 0.35, d: 1.0, rx: 1, ry: 0, rz: 0, rs: 0.005 };

    const _VS = `
        uniform float time;
        uniform float resonance[12];
        uniform int   mode;
        uniform float maxHeight;
        uniform float hpd;
        varying float vVal;
        varying float vGlow;
        varying vec3  vNormal;
        varying vec2  vUv;

        float hash(vec3 p) {
            p = fract(p * 0.3183099 + 0.1); p *= 17.0;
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
            float v=0.0; float a=0.5;
            for(int i=0;i<4;i++){v+=a*noise(p);p*=2.0;a*=0.5;}
            return v;
        }
        float getNoise(vec3 p, float t) {
            if(mode==0) return (sin(p.x+t)*0.4+sin(p.y*1.1-t)*0.4+sin(p.z*1.7+t)*0.4+1.2)/2.5;
            if(mode==1) return fract(sin(atan(p.y,p.x)*3.0+length(p.xy)*2.0+t));
            if(mode==2) return sin((p.x+sin(p.x+t*0.2))*1.5+(p.y+sin(p.y+t*0.3))*1.1)*0.3+0.5;
            if(mode==3) return fract(length(sin(p+t))*0.5+length(cos(p*0.8-t))*0.5);
            if(mode==4) return fract(p.x*0.2+p.y*0.2+sin(p.z+t));
            if(mode==5) return fract(sin(dot(floor(p*1.5+t*0.1),vec3(12.9,78.2,45.1)))*437.5);
            if(mode==6) return fbm(p+t*0.2);
            if(mode==7) return fract(sin(dot(p,vec3(1,7,3)))*(sin(t)*0.5+0.5));
            return fract(sin(p.x*1.2+p.y*1.5+t*0.2)*10.0);
        }

        void main() {
            vUv = uv;
            vec3 pos = position * 2.5;
            float v  = getNoise(pos, time * 0.4);
            vVal     = v;
            vNormal  = normal;

            int   id  = clamp(int(floor(v * 12.0)), 0, 11);
            float res = resonance[id];
            vec3  nPos = position;

            if(res > 0.0) {
                float target = float(id);
                float dAccum = 0.0;
                float steps[3] = float[3](0.04, 0.1, 0.18);
                for(int i=0; i<3; i++) {
                    float e = steps[i];
                    if(floor(getNoise(pos+vec3(e,0,0),time*0.4)*12.0)==target) dAccum+=0.083;
                    if(floor(getNoise(pos-vec3(e,0,0),time*0.4)*12.0)==target) dAccum+=0.083;
                    if(floor(getNoise(pos+vec3(0,e,0),time*0.4)*12.0)==target) dAccum+=0.083;
                    if(floor(getNoise(pos-vec3(0,e,0),time*0.4)*12.0)==target) dAccum+=0.083;
                }
                float densityModifier = mix(1.0, pow(dAccum*4.0,2.0), hpd);
                float centerVal = (float(id)+0.5)/12.0;
                float halfBand  = 0.5/12.0;
                float prox = clamp(1.0-abs(v-centerVal)/halfBand, 0.0, 1.0);

                float h = 0.0;
                if(mode==5) {
                    h = res*maxHeight*densityModifier*smoothstep(0.0,1.0,prox)*(sin(time*10.0)*0.1+0.9);
                } else {
                    float needleProx = pow(prox,5.0);
                    float vibration  = fract(time*45.0+pos.x);
                    h = res*maxHeight*densityModifier*needleProx*vibration;
                }
                nPos  += normal * h;
                vGlow  = h * 7.0;
            }
            gl_Position = projectionMatrix * modelViewMatrix * vec4(nPos, 1.0);
        }
    `;

    const _FS = `
        varying float vVal;
        varying float vGlow;
        varying vec3  vNormal;
        varying vec2  vUv;
        uniform float time;

        void main() {
            int id = clamp(int(floor(vVal*12.0)), 0, 11);

            // 12 pitch-class colours: C D E F G A B across the spectrum
            vec3 c[12];
            c[0]  = vec3(1.00, 0.15, 0.05);  // C   red
            c[1]  = vec3(1.00, 0.50, 0.00);  // C#  orange
            c[2]  = vec3(1.00, 0.90, 0.00);  // D   yellow
            c[3]  = vec3(0.45, 1.00, 0.00);  // D#  yellow-green
            c[4]  = vec3(0.00, 1.00, 0.20);  // E   green
            c[5]  = vec3(0.00, 1.00, 0.75);  // F   spring-green
            c[6]  = vec3(0.00, 0.95, 1.00);  // F#  cyan
            c[7]  = vec3(0.00, 0.45, 1.00);  // G   sky-blue
            c[8]  = vec3(0.05, 0.05, 1.00);  // G#  blue
            c[9]  = vec3(0.50, 0.00, 1.00);  // A   violet
            c[10] = vec3(0.90, 0.00, 1.00);  // A#  purple-magenta
            c[11] = vec3(1.00, 0.00, 0.45);  // B   pink

            float grid = abs(sin(vUv.x*60.0))*abs(sin(vUv.y*60.0));
            grid = step(0.97, grid)*0.12;
            float scan = step(0.98, sin(vUv.y*200.0+time*10.0))*0.05;
            float rim  = pow(1.0-max(dot(vNormal,vec3(0,0,1)),0.0),4.0)*0.25;

            vec3 base       = c[id] * 0.6;
            vec3 glow       = c[id] * vGlow;
            vec3 finalColor = base + glow + grid + scan + (c[id]*rim);
            gl_FragColor = vec4(finalColor, 1.0);
        }
    `;

    function init() {
        scene    = new THREE.Scene();
        camera   = new THREE.PerspectiveCamera(50, window.innerWidth/window.innerHeight, 0.1, 1000);
        renderer = new THREE.WebGLRenderer({ antialias: true });
        renderer.setSize(window.innerWidth, window.innerHeight);
        renderer.setPixelRatio(window.devicePixelRatio > 1 ? 2 : 1);
        document.body.appendChild(renderer.domElement);
        renderer.domElement.style.cssText = 'position:fixed;top:0;left:0;';

        mesh = new THREE.Mesh(
            new THREE.SphereGeometry(2, 320, 320),
            new THREE.ShaderMaterial({
                uniforms: {
                    time:      { value: 0.0 },
                    resonance: { value: new Float32Array(12) },
                    mode:      { value: 0 },
                    maxHeight: { value: 0.8 },
                    hpd:       { value: 1.0 }
                },
                vertexShader:   _VS,
                fragmentShader: _FS
            })
        );
        scene.add(mesh);
        camera.position.z = 7;

        window.updateVibe = (id, v) => {
            if (mesh) mesh.material.uniforms.resonance.value[id] = v;
        };
        window.updateSettings = (m, h, d, rx, ry, rz, rs) => {
            p = { m, h, d, rx, ry, rz, rs };
            mesh.material.uniforms.mode.value      = m;
            mesh.material.uniforms.maxHeight.value = h;
            mesh.material.uniforms.hpd.value       = d;
        };
        isReady = true;
    }

    function animate() {
        requestAnimationFrame(animate);
        if (isReady) {
            mesh.material.uniforms.time.value += 0.01;
            mesh.rotation.x += p.rx * p.rs;
            mesh.rotation.y += p.ry * p.rs;
            mesh.rotation.z += p.rz * p.rs;
            renderer.render(scene, camera);
        }
    }
    init(); animate();

    window.onresize = () => {
        renderer.setSize(window.innerWidth, window.innerHeight);
        camera.aspect = window.innerWidth / window.innerHeight;
        camera.updateProjectionMatrix();
    };
</script></body></html>"
    }

    // ── Settings button (top-right) ──────────────────────────────────────────
    Button {
        text: "⚙  SETTINGS"
        anchors.top:     parent.top
        anchors.right:   parent.right
        anchors.margins: 10
        z: 10
        background: Rectangle {
            color: parent.down ? "#00ffff" : "#0a0a0a"
            border.color: "#00ffff"; border.width: 1; radius: 3
        }
        contentItem: Text {
            text: parent.text; color: parent.down ? "black" : "#00ffff"
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
            font.pixelSize: 12
        }
        onClicked: settingsPopup.open()
    }

    // ── Settings popup ───────────────────────────────────────────────────────
    Popup {
        id: settingsPopup
        width: 400; height: 430
        x: parent.width - width - 10
        y: 50
        modal: false
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            color: "#050505"; border.color: "#1a1a1a"; border.width: 1; radius: 4
        }
        padding: 16

        ColumnLayout {
            anchors.fill: parent
            spacing: 8

            Label {
                text: "SURGICAL SPECTRUM"
                color: "#00ffff"; font.pixelSize: 13; font.bold: true; font.letterSpacing: 2
            }

            Label { text: "SIGNAL GENERATOR MODE"; color: "#888"; font.pixelSize: 11 }
            ComboBox {
                id: comboMode
                Layout.fillWidth: true
                model: ["Standard Sine", "Vortex Helix", "Fluid Warp",
                        "Metaballs", "Stripes", "Tectonic", "Fractal fBM", "Curl Flow"]
                onActivated: autoInjectTimer.restart()
            }

            Label { text: "PHASE DENSITY (HPD)"; color: "#888"; font.pixelSize: 11 }
            Slider {
                id: hpdSlider
                from: 0.0; to: 1.0; value: 1.0
                Layout.fillWidth: true
                onMoved: autoInjectTimer.restart()
            }

            Label { text: "PEAK AMPLITUDE"; color: "#888"; font.pixelSize: 11 }
            Slider {
                id: sliderHeight
                from: 0.1; to: 2.5; value: 0.8
                Layout.fillWidth: true
                onMoved: autoInjectTimer.restart()
            }

            Label { text: "ANGULAR VELOCITY"; color: "#888"; font.pixelSize: 11 }
            Slider {
                id: sliderRotSpeed
                from: 0.0; to: 0.1; value: 0.005
                Layout.fillWidth: true
                onMoved: autoInjectTimer.restart()
            }

            Label { text: "VECTOR BIAS  (X / Y / Z)"; color: "#888"; font.pixelSize: 11 }
            RowLayout {
                spacing: 8
                TextField { id: txtX; text: "1.0"; Layout.preferredWidth: 80; onTextChanged: autoInjectTimer.restart() }
                TextField { id: txtY; text: "0.0"; Layout.preferredWidth: 80; onTextChanged: autoInjectTimer.restart() }
                TextField { id: txtZ; text: "0.0"; Layout.preferredWidth: 80; onTextChanged: autoInjectTimer.restart() }
            }

            Item { Layout.fillHeight: true }

            Button {
                Layout.fillWidth: true
                text: "COMMIT SYNC"
                background: Rectangle {
                    color: parent.down ? "#00ffff" : "#111"
                    border.color: "#00ffff"; border.width: 1
                }
                contentItem: Text {
                    text: parent.text; color: parent.down ? "black" : "#00ffff"
                    horizontalAlignment: Text.AlignHCenter
                }
                onClicked: root.injectSettings()
            }
        }
    }
}
