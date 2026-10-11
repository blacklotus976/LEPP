import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtWebEngine 6.5
import QtQuick.Dialogs
import "../plugin_interfaces"

Plugin2DInterface {
    id: volumetricGod
    pluginName: "Pyromania Vol:1"
    property bool bgEnabled: false
    property int visualMode: 0
    property var modeNames: ["Candles", "None", "Plasma Flames", "JuliaSmoke", "Basic Flame"]
    function nextMode() {
        visualMode = (visualMode + 1) % modeNames.length;
    }
    property color bgThemeColor: "#ff4500"
    property real bgOpacity: 0.8
    property int fireMaxHeight: 70
    property bool shortCandles: true
    property real climbSpeed: 0.02
    property int candleMaxHeight: 65
    property var noteToIdx: ({})
    property color waxTop: "#e48825"
    property color waxMiddle: "#833c03"
    property color waxBottom: "#1c0900"
    property color rimColor: "#d47401"
    property color rimInner: "#eaa121"
    property color flameColor: "#ffffff"
    property color glowColor: "#ff6000"
    property color glowShadow: "#dc8a0c"
    property string activeTarget: ""
    property var activeStates: ({})


    property color flameInner: "#ffff99"
    property color flameMid: "#ffcc00"
    property color flameOuter: "#ff1a00"
    property color flameGlowColor: "#551100"


    property int mode3SMOKE_TEXTURE_DOWNSAMPLE: 1
    property real mode3SMOKE_DENSITY_DISSIPATION: 0.99
    property real mode3SMOKE_VELOCITY_DISSIPATION: 0.99
    property real mode3SMOKE_PRESSURE_DISSIPATION: 0.8
    property int mode3SMOKE_PRESSURE_ITERATIONS: 25
    property real mode3SMOKE_CURL: 20
    property real mode3SMOKE_SPLAT_RADIUS: 0.0001
    property int mode3SMOKE_Power: 1500
    property int mode3SMOKE_Layers: 3
    property real mode3SMOKE_ColourDensity: 1.2


    property color simpleFlameInner: "#ffff99"
    property color simpleFlameOuter: "#ff4500"
    property real simpleFlameClimbSpeed: 2000 // Slider units
    property int simpleFlameMaxHeight: 70

    function onNoteEvent(note, isPressed) {
        activeStates[note] = isPressed;

        if (!keys[note]) return;

        let keyObj = keys[note];
        let pos = volumetricGod.mapFromItem(keyObj, keyObj.width / 2, 0);
        let isBlack = note.includes("#");
        let idx = noteToIdx[note];

        let currentView = activeModuleLoader.item;
        if (!currentView || !currentView.isReady) return;


        if (visualMode === 0) {
            currentView.runJavaScript("updateSync(" + idx + "," + pos.x + "," + (isPressed ? 1 : 0) + "," + isBlack + "," + climbSpeed + "," + candleMaxHeight + ")");
        }

        else if (visualMode === 2) {

            if (idx !== undefined) {
                currentView.runJavaScript("updateSync(" + idx + "," + pos.x + "," + (isPressed ? 1 : 0) + "," + isBlack + "," + climbSpeed + "," + candleMaxHeight + ")");
            } else {
                console.log("PIXI Error: idx is undefined for note " + note);
            }
        }
        else if (visualMode === 3) {
            currentView.runJavaScript(`updateKeySync("${note}", ${isPressed}, ${pos.x / volumetricGod.width})`);
        }
        else if (visualMode === 4) {
            // Note: Dividing by 50000 here ensures the JS gets a small decimal like 0.04
            let jsSpeed = simpleFlameClimbSpeed / 50000.0;
            currentView.runJavaScript("updateSync(" + idx + "," + pos.x + "," + pos.y + "," + (isPressed ? 1 : 0) + "," + jsSpeed + "," + simpleFlameMaxHeight + ")");
        }
    }



    function syncCandlesStyles() {
        if (visualMode !== 0 || !activeModuleLoader.item || !activeModuleLoader.item.isReady) return;

        let js = `(function() {
            var r = document.documentElement.style;
            r.setProperty('--w-top', '${waxTop}');
            r.setProperty('--w-mid', '${waxMiddle}');
            r.setProperty('--w-bot', '${waxBottom}');
            r.setProperty('--rm', '${rimColor}');
            r.setProperty('--ri', '${rimInner}');
            r.setProperty('--fc', '${flameColor}');
            r.setProperty('--gc', '${glowColor}');
            r.setProperty('--gs', '${glowShadow}');
            r.setProperty('--wh', '${shortCandles ? "120px" : "300px"}');
            r.setProperty('--wb', '${shortCandles ? "0px" : "40px"}');
            r.setProperty('--bb', '${shortCandles ? "25px" : "100px"}');
        })();`;
        activeModuleLoader.item.runJavaScript(js);
    }


    function syncFlameParams() {
        if (visualMode !== 2 || !activeModuleLoader.item || !activeModuleLoader.item.isReady) return;
        let h = fireMaxHeight / 100.0;
        let cmd = "updateParams(" + h + ",'" + flameInner + "','" + flameMid + "','" + flameOuter + "','" + flameGlowColor + "')";
        activeModuleLoader.item.runJavaScript(cmd);
    }

    function syncSmokePhysics() {
        if (visualMode !== 3 || !activeModuleLoader.item || !activeModuleLoader.item.isReady) return;
        let js = `updateConfig(${mode3SMOKE_TEXTURE_DOWNSAMPLE}, ${mode3SMOKE_DENSITY_DISSIPATION}, ${mode3SMOKE_VELOCITY_DISSIPATION}, ${mode3SMOKE_PRESSURE_DISSIPATION}, ${mode3SMOKE_PRESSURE_ITERATIONS}, ${mode3SMOKE_CURL}, ${mode3SMOKE_SPLAT_RADIUS}, ${mode3SMOKE_Power}, ${mode3SMOKE_Layers}, ${mode3SMOKE_ColourDensity})`;
        activeModuleLoader.item.runJavaScript(js);
    }


    function syncSimpleFlameSettings() {
        if (visualMode !== 4 || !activeModuleLoader.item || !activeModuleLoader.item.isReady) return;

        // Convert the 500-5000 slider range into a 0.01 - 0.1 range for JS
        let normalizedSpeed = simpleFlameClimbSpeed / 50000.0;

        activeModuleLoader.item.runJavaScript(`
            if (window.updateColors) {
                updateColors("${simpleFlameInner}", "${simpleFlameOuter}");
            }
            if (window.updateGeneralSettings) {
                updateGeneralSettings(${simpleFlameMaxHeight}, ${normalizedSpeed});
            }
        `);
    }

    ColorDialog {
        id: generalColorPicker
        onAccepted: {
            if (activeTarget === "fire") {
                bgThemeColor = selectedColor;
            } else {
                volumetricGod[activeTarget] = selectedColor;
            }

            if (activeTarget === "fire") {
            }
            else if (visualMode === 0) {
                syncCandlesStyles();
            }
            else if (visualMode === 2) {
                syncFlameParams();
            }
            else if (visualMode === 4) {
                syncSimpleFlameSettings();
            }
        }
    }

    Image {
        id: fireTextureSource
        source: "fire.png"
        visible: false
        fillMode: Image.Tile
        horizontalAlignment: Image.AlignHCenter
        verticalAlignment: Image.AlignTop
        mipmap: true
    }

    Rectangle {
        visible: bgEnabled
        enabled: bgEnabled
        anchors.fill: parent
        color: "transparent"
        ShaderEffect {
            id: bgLayer
            anchors.fill: parent
            visible: bgEnabled
            opacity: bgOpacity
            property real time: 0
            property real limitY: volumetricGod.fireMaxHeight / 100.0
            property real seed: 15.5
            property real magnitude: 2.5
            property real lacunarity: 3.0
            property real gain: 0.6
            property variant fireTex: fireTextureSource
            property vector3d fireColor: Qt.vector3d(bgThemeColor.r, bgThemeColor.g, bgThemeColor.b)
            fragmentShader: "VolumetricFire.frag.qsb"
            NumberAnimation on time {
                from: 0;
                to: 100;
                duration: 25000;
                loops: Animation.Infinite
            }
        }
    }


    Component{
        id: candleComponent
        WebEngineView {
            id: candleView
            anchors.fill: parent
            backgroundColor: "transparent"
            visible: visualMode === 0
            enabled: false

            z: visualMode === 0 ? 2 : 0

            property bool isReady: false
            onLoadingChanged: (req) => {
                if(req.status === WebEngineView.LoadSucceededStatus) {
                    isReady = true;
                    syncCandlesStyles();
                    let kList = Object.keys(keys);
                    let map = {};
                    for(let i=0; i < kList.length; i++) { map[kList[i]] = i; }
                    noteToIdx = map;
                    candleView.runJavaScript("if(window.initWorld) initWorld(" + kList.length + ");");
                }
            }
            Component.onCompleted: loadHtml(htmlContainer)
            readonly property string htmlContainer: `
                <!DOCTYPE html>
                <html>
                <head>
                    <style>
                        :root {
                            --w-top: #e48825; --w-mid: #833c03; --w-bot: #1c0900;
                            --rm: #d47401; --ri: #eaa121; --fc: #ffffff; --gc: #ff6000; --gs: #dc8a0c;
                            --wh: 120px; --wb: 0px; --bb: 25px;
                        }
                        *, *:before, *:after { margin: 0; padding: 0; box-sizing: border-box; position: absolute; content: ""; }
                        body { background: transparent; overflow: hidden; width: 100vw; height: 100vh; }
                        #world { width: 100%; height: 100%; }
                        .holder { width: 150px; height: 400px; transform: translateX(-50%) scale(0.5); transform-origin: bottom center; position: absolute;  }
                        .white-key { bottom: var(--wb); z-index: 10; }
                        .black-key { bottom: var(--bb); z-index: 5; filter: brightness(0.7); }
                        .candle { bottom: 0; width: 150px; height: var(--wh); border-radius: 150px / 40px; background: linear-gradient(var(--w-top), #e78e0e, var(--w-mid), #4c1a03 50%, var(--w-bot)); box-shadow: inset 20px -30px 50px 0 rgba(0, 0, 0, 0.4), inset -20px 0 50px 0 rgba(0, 0, 0, 0.4); }
                        .candle:before { width: 100%; height: 40px; border-radius: 50%; border: 2px solid var(--rm); background: radial-gradient(var(--ri), #8e4901 45%, var(--rm) 80%); }
                        .thread { width: 6px; height: 36px; top: -17px; left: 50%; border-radius: 40% 40% 0 0; transform: translateX(-50%); background: linear-gradient(#d6994a, #4b232c, #121212, black, #e8bb31 90%); }
                        .flame { width: 24px; height: 0px; left: 50%; transform-origin: 50% 100%; transform: translateX(-50%); bottom: 100%; border-radius: 50% 50% 20% 20%; background: linear-gradient(var(--fc) 80%, transparent); background-color: var(--fc); opacity: 0; }
                        .glow { width: 26px; height: 60px; border-radius: 50% 50% 35% 35%; left: 50%; top: -48px; transform: translateX(-50%); background: rgba(0, 133, 255, .7); opacity: 0; box-shadow: 0 -40px 30px 0 var(--gs), 0 40px 50px 0 var(--gs); }
                        .blinking-glow { width: 100px; height: 180px; left: 50%; top: -55%; transform: translateX(-50%); border-radius: 50%; background: var(--gc); filter: blur(20px); opacity: 0; }
                        .holder[data-s="1"] .flame, .holder[data-s="1"] .glow, .holder[data-s="1"] .blinking-glow { 
                            opacity: 1; 
                            transition: opacity 0.3s ease-in; 
                        }
                        .holder[data-s="0"] .flame { 
                            animation: flickerOut 0.4s forwards; 
                        }
                        .holder[data-s="0"] .glow, .holder[data-s="0"] .blinking-glow { 
                            opacity: 0; 
                            transition: opacity 0.2s ease-out; 
                        }
                        @keyframes flickerOut {
                            0% { opacity: 1; transform: translateX(-50%) scale(1); }
                            20% { opacity: 0.8; transform: translateX(-55%) scaleX(0.5) scaleY(1.2); }
                            40% { opacity: 1; transform: translateX(-45%) scaleX(0.8) scaleY(0.8); }
                            60% { opacity: 0.4; transform: translateX(-50%) scaleX(0.2) scaleY(1.5); }
                            100% { opacity: 0; transform: translateX(-50%) translateY(-20px) scale(0); }
                        }
                    </style>
                </head>
                <body><div id="world"></div>
                    <script>
                        const candles = [];
                        const world = document.getElementById('world');
                
                        window.initWorld = function(count) {
                            world.innerHTML = '';
                            for(let i=0; i<count; i++) {
                                const div = document.createElement('div');
                                div.className = 'holder';
                                div.innerHTML = '<div class="blinking-glow"></div><div class="candle"><div class="thread"></div><div class="glow"></div><div class="flame"></div></div>';
                                div.style.display = 'none';
                                world.appendChild(div);
                                
                                candles[i] = { 
                                    el: div, 
                                    f: div.querySelector('.flame'), 
                                    b: div.querySelector('.blinking-glow'),
                                    g: div.querySelector('.glow'), 
                                    h: 0, 
                                    active: false 
                                };
                            }
                            requestAnimationFrame(renderLoop);
                        };
                
                        window.updateSync = function(idx, x, isDown, isBlack, speed, maxH) {
                            const c = candles[idx];
                            if (!c) return;
                            c.el.style.display = 'block';
                            c.el.className = 'holder ' + (isBlack ? 'black-key' : 'white-key');
                            c.el.style.left = x + 'px';
                            c.active = isDown;
                            c.speed = speed;
                            c.maxH = maxH;
                        };
                
                        function renderLoop() {
                            const vH = window.innerHeight;
                            var i = candles.length; 
                            while (i--) { 
                                var c = candles[i];
                                if (!c.active && c.h <= 0) continue; 
                                
                                if (c.active) {
                                    if (c.h < 1.0) c.h += c.speed;
                                    if (c.el.getAttribute('data-s') !== '1') c.el.setAttribute('data-s', '1');
                                } else {
                                    if (c.h > 0) {
                                        c.h = 0; 
                                        c.el.setAttribute('data-s', '0');
                                    }
                                }
                                
                                var peak = (vH * (c.maxH / 100));
                                c.f.style.height = (120 + (c.h * peak)).toFixed(1) + 'px';
                                c.b.style.opacity = (c.h * 0.8).toFixed(2);
                                c.b.style.transform = 'translateX(-50%) scale(' + (0.5 + c.h).toFixed(2) + ')';
                            }
                            requestAnimationFrame(renderLoop);
                        }
                    </script>
                </body>
                </html>`
        }
    }

    Component{
        id: flameComponent

        WebEngineView {
            id: flameView
            anchors.fill: parent
            backgroundColor: "transparent"
            visible: visualMode === 2
            enabled: false
            z: 10

            property bool isReady: false
            onLoadingChanged: (req) => {
                if(req.status === WebEngineView.LoadSucceededStatus) {
                    isReady = true;
                    let kList = Object.keys(keys);
                    let map = {};
                    for(let i=0; i < kList.length; i++) { map[kList[i]] = i; }
                    noteToIdx = map;
                    flameView.runJavaScript("initWorld(" + kList.length + ");");
                }
            }

            Component.onCompleted: loadHtml(pixiHtmlSource)

            readonly property string pixiHtmlSource: `
        <!DOCTYPE html>
        <html>
        <head>
            <style>
                body { background: transparent; margin: 0; overflow: hidden; width: 100vw; height: 100vh; }
                canvas { width: 100%; height: 100%; }
            </style>
        </head>
        <body>
            <canvas id="glCanvas"></canvas>
            <script id="vs" type="x-shader/x-vertex">
                attribute vec2 position;
                attribute vec2 uv;
                varying vec2 vUv;
                uniform vec2 uResolution;
                uniform vec2 uOffset;
                uniform float uMaxH; 
        
                void main() {
                    vec2 pos = (position * vec2(0.25, 0.7 * uMaxH)); 
                    float glX = (uOffset.x / uResolution.x) * 2.0 - 1.0;
                    float glY = -1.0; 
                    gl_Position = vec4(pos.x + glX, pos.y + glY + (0.7 * uMaxH), 0.0, 1.0);
                    vUv = uv;
                }
            </script>
        
            <script id="fs" type="x-shader/x-fragment">
                precision highp float;
                varying vec2 vUv;
                uniform float uTime;
                uniform vec3 uCol1; 
                uniform vec3 uCol2;
                uniform vec3 uCol3; 
                uniform vec3 uGlowCol;
                uniform float uEvap;
                
                vec2 hash(vec2 p) {
                    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
                    return -1.0 + 2.0 * fract(sin(p) * 43758.5453123);
                }
                
                float noise(vec2 p) {
                    vec2 i = floor(p); vec2 f = fract(p);
                    vec2 u = f*f*(3.0-2.0*f);
                    return mix(mix(dot(hash(i + vec2(0.0,0.0)), f - vec2(0.0,0.0)), 
                                   dot(hash(i + vec2(1.0,0.0)), f - vec2(1.0,0.0)), u.x),
                               mix(dot(hash(i + vec2(0.0,1.0)), f - vec2(0.0,1.0)), 
                                   dot(hash(i + vec2(1.0,1.0)), f - vec2(1.0,1.0)), u.x), u.y);
                }
                
                float fbm(vec2 p) {
                    float v = 0.0; float a = 0.5;
                    for (int i = 0; i < 5; i++) {
                        v += a * noise(p);
                        p *= 2.02; a *= 0.5;
                    }
                    return v + 0.5;
                }
                
                mat2 rotz(float a) { float c=cos(a), s=sin(a); return mat2(c,-s,s,c); }
                
                void main() {
                    vec2 uv = vUv;
                    vec2 _uv = uv;
                    
        
                    float squeeze = 1.0 / max(0.1, uEvap);
                    uv.x = (uv.x - 0.5) * squeeze + 0.5;
                    
                    uv -= vec2(0.5);
                    float timeScale = uTime * 2.5;
                    float variationH = fbm(vec2(timeScale * 0.5)) * 1.1;
                    
        
                    vec2 offset = vec2(0.0, -timeScale * 0.4); 
                    float f = fbm(uv * 2.0 + offset); 
                    float l = max(0.1, length(uv));
                    
        
                    uv += rotz(((f - 0.5) / l) * smoothstep(-0.2, 0.4, _uv.y) * 0.8) * uv;
        
                    float flame = 1.3 - length(uv.x) * 5.0;
                    flame *= smoothstep(0.0, 0.1, uEvap - (_uv.y * 0.5));
                    flame *= smoothstep(1.0, variationH * 0.5, _uv.y);
                    flame = clamp(flame, 0.0, 1.0);
                    flame = pow(flame, 3.0) / smoothstep(1.1, -0.1, _uv.y);
                    
        
                    vec3 col = mix(uCol2, uCol1, flame);
                    col = mix(uCol3, col, smoothstep(0.0, 1.6, flame));
                    
        
                    float centerL = 1.0 - (length(_uv - vec2(0.5, 0.2)) / 0.5);
                    float haloIntensity = fbm(vec2(timeScale * 0.2)) * max(0.0, centerL) * uEvap;
                    vec3 haloRGB = uGlowCol * haloIntensity * 1.5;
                    
        
                    vec3 finalRGB = (col * flame) + haloRGB;
                
        
                    finalRGB *= mix(0.9, 1.1, hash(uv + uTime).x);
                
        
                    gl_FragColor = vec4(finalRGB, max(flame, haloIntensity * 0.5));
                }
            </script>
        
            <script>
            
                let p_maxH = 1.0;
                let p_cols = { 
                    c1: [1, 1, 0.6], 
                    c2: [1, 0.8, 0], 
                    c3: [1, 0.1, 0], 
                    glow: [0.33, 0.06, 0] 
                };
                
                window.updateParams = function(maxH, c1, c2, c3, glow) {
                    p_maxH = maxH;
                    const toRgb = (hex) => {
                        if (!hex || typeof hex !== 'string') return [1, 0.5, 0]; 
                        let c = hex.startsWith('#') ? hex.substring(1) : hex;
                        if (c.length === 3) c = c.split('').map(x => x + x).join('');
                        return [
                            parseInt(c.substring(0, 2), 16) / 255 || 0,
                            parseInt(c.substring(2, 4), 16) / 255 || 0,
                            parseInt(c.substring(4, 6), 16) / 255 || 0
                        ];
                    };
                    p_cols.c1 = toRgb(c1);
                    p_cols.c2 = toRgb(c2);
                    p_cols.c3 = toRgb(c3);
                    p_cols.glow = toRgb(glow);
                };
                const canvas = document.getElementById('glCanvas');
                const gl = canvas.getContext('webgl', { alpha: true, premultipliedAlpha: false });
                gl.enable(gl.BLEND);
                gl.blendFunc(gl.SRC_ALPHA, gl.ONE);
                gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
                let program, flames = [];
        
                function createShader(gl, type, source) {
                    const s = gl.createShader(type);
                    gl.shaderSource(s, source);
                    gl.compileShader(s);
                    return s;
                }
        
                window.initWorld = function(count) {
                    const vs = createShader(gl, gl.VERTEX_SHADER, document.getElementById('vs').textContent);
                    const fs = createShader(gl, gl.FRAGMENT_SHADER, document.getElementById('fs').textContent);
                    program = gl.createProgram();
                    gl.attachShader(program, vs);
                    gl.attachShader(program, fs);
                    gl.linkProgram(program);
                    gl.useProgram(program);
        
                    const buffer = gl.createBuffer();
                    gl.bindBuffer(gl.ARRAY_BUFFER, buffer);
                    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([
                        -1,-1,0,0, 1,-1,1,0, -1,1,0,1, 1,1,1,1
                    ]), gl.STATIC_DRAW);
        
                    const pLoc = gl.getAttribLocation(program, 'position');
                    const uLoc = gl.getAttribLocation(program, 'uv');
                    gl.enableVertexAttribArray(pLoc);
                    gl.vertexAttribPointer(pLoc, 2, gl.FLOAT, false, 16, 0);
                    gl.enableVertexAttribArray(uLoc);
                    gl.vertexAttribPointer(uLoc, 2, gl.FLOAT, false, 16, 8);
        
                    for(let i=0; i<count; i++) flames[i] = { x:0, y:0, active:false };
                    resize();
                    requestAnimationFrame(render);
                };
        
                function resize() {
                    canvas.width = window.innerWidth;
                    canvas.height = window.innerHeight;
                    gl.viewport(0, 0, canvas.width, canvas.height);
                }
                window.onresize = resize;
        
                window.updateSync = function(idx, x, isDown, isBlack) {
                    if(!flames[idx]) return;
                    flames[idx].active = !!isDown;
                    flames[idx].x = x;
                    flames[idx].y = isBlack ? 40 : 10;
                };
        
                function render(time) {
                    gl.clear(gl.COLOR_BUFFER_BIT);
                    if (!program) {
                        requestAnimationFrame(render);
                        return;
                    }
                    gl.useProgram(program);
                
                    gl.uniform1f(gl.getUniformLocation(program, 'uTime'), time * 0.001);
                    gl.uniform2f(gl.getUniformLocation(program, 'uResolution'), canvas.width, canvas.height);
                    
                    gl.uniform3fv(gl.getUniformLocation(program, 'uCol1'), new Float32Array(p_cols.c1));
                    gl.uniform3fv(gl.getUniformLocation(program, 'uCol2'), new Float32Array(p_cols.c2));
                    gl.uniform3fv(gl.getUniformLocation(program, 'uCol3'), new Float32Array(p_cols.c3));
                    gl.uniform3fv(gl.getUniformLocation(program, 'uGlowCol'), new Float32Array(p_cols.glow));
                
                    const uOff = gl.getUniformLocation(program, 'uOffset');
                    const uMaxH = gl.getUniformLocation(program, 'uMaxH');
                    const uEvapLoc = gl.getUniformLocation(program, 'uEvap');
                
                    flames.forEach(f => {
                        if (f.evap === undefined) f.evap = 0;
                
                        if(f.active) {
                            f.evap = 1.0; 
                        } else {
                            f.evap = Math.max(0.0, f.evap - 0.08); 
                        }
                
                        if(f.evap > 0.001) {
                            gl.uniform1f(uMaxH, p_maxH);
                            gl.uniform1f(uEvapLoc, f.evap);
                            gl.uniform2f(uOff, f.x, f.y);
                            gl.drawArrays(gl.TRIANGLE_STRIP, 0, 4);
                        }
                    });
                    requestAnimationFrame(render);
                }
            </script>
        </body>
        </html>
            `
        }
    }

    Component{
        id: smokeComponent

        WebEngineView {
            id: smokeBurstView
            anchors.fill: parent
            backgroundColor: "transparent"
            visible: visualMode === 3
            enabled: false
            zoomFactor: 1.0

            property bool isReady: false

            onLoadingChanged: (req) => {
                if(req.status === WebEngineView.LoadSucceededStatus) {
                    isReady = true;
                }
            }

            Component.onCompleted: {
                smokeBurstView.loadHtml(`
        <!DOCTYPE html>
        <html>
        <head>
            <style>
                body { background: transparent; margin: 0; overflow: hidden; width: 100vw; height: 100vh; }
                canvas { width: 100%; height: 100%; display: block; }
            </style>
        </head>
        <body>
            <canvas id="fluidCanvas"></canvas>
            <script>
                'use strict';
                const canvas = document.getElementById('fluidCanvas');
                let lastTime = Date.now();
                const dpr = window.devicePixelRatio || 1;
                var activeKeys = {}; 
                var burstPower = 1500;
                var burstLayers = 3;
                var config = {
                    TEXTURE_DOWNSAMPLE: 1,
                    DENSITY_DISSIPATION: 0.99,
                    VELOCITY_DISSIPATION: 0.99,
                    PRESSURE_DISSIPATION: 0.8,
                    PRESSURE_ITERATIONS: 25,
                    CURL: 20,
                    SPLAT_RADIUS: 0.0001,
                    COLOR_DENSITY: 1.2
                };
        
                window.updateKeySync = function(note, isPressed, xPct) {
                    if (isPressed) {
                        if (!activeKeys[note] || !activeKeys[note].active) {
                            activeKeys[note] = { 
                                x: xPct, 
                                color: [Math.random() + 0.2, Math.random() + 0.2, Math.random() + 0.2] 
                            };
                        }
                        activeKeys[note].active = true;
                    } else {
                        if (activeKeys[note]) activeKeys[note].active = false;
                    }
                };
                  
                window.updateConfig = function(text_down, dens, vel, press_diss, press_iter, curl, radius, power, layers, colDens) {
                    config.TEXTURE_DOWNSAMPLE = text_down;
                    config.DENSITY_DISSIPATION = dens;
                    config.VELOCITY_DISSIPATION = vel;
                    config.PRESSURE_DISSIPATION = press_diss;
                    config.PRESSURE_ITERATIONS = press_iter;
                    config.CURL = curl;
                    config.SPLAT_RADIUS = radius;
                    burstPower = power;
                    burstLayers = layers;
                    config.COLOR_DENSITY = colDens;
                };
        
                var gl, ext, support_linear_float;
                var textureWidth, textureHeight, density, velocity, divergence, curl, pressure;
                var clearProgram, displayProgram, splatProgram, advectionProgram, divergenceProgram, curlProgram, vorticityProgram, pressureProgram, gradienSubtractProgram;
        
                function getWebGLContext( canvas ) {
                    var params = { alpha: true, depth: false, stencil: false, antialias: false };
                    var ctx = canvas.getContext( 'webgl2', params ) || canvas.getContext( 'webgl', params ) || canvas.getContext( 'experimental-webgl', params );
                    var isWebGL2 = !!canvas.getContext( 'webgl2', params );
                    var halfFloat = ctx.getExtension( 'OES_texture_half_float' );
                    var support_linear = ctx.getExtension( 'OES_texture_half_float_linear' );
                    if ( isWebGL2 ) {
                        ctx.getExtension( 'EXT_color_buffer_float' );
                        support_linear = ctx.getExtension( 'OES_texture_float_linear' );
                    }
                    ctx.clearColor( 0.0, 0.0, 0.0, 0.0 );
                    return { 
                        gl: ctx, 
                        ext: { 
                            internalFormat: isWebGL2 ? ctx.RGBA16F : ctx.RGBA, 
                            internalFormatRG: isWebGL2 ? ctx.RG16F : ctx.RGBA, 
                            formatRG: isWebGL2 ? ctx.RG : ctx.RGBA, 
                            texType: isWebGL2 ? ctx.HALF_FLOAT : (halfFloat ? halfFloat.HALF_FLOAT_OES : ctx.UNSIGNED_BYTE) 
                        }, 
                        support_linear_float: support_linear 
                    };
                }
        
                function GLProgram( vertexShader, fragmentShader ) {
                    this.uniforms = {};
                    this.program = gl.createProgram();
                    gl.attachShader( this.program, vertexShader );
                    gl.attachShader( this.program, fragmentShader );
                    gl.linkProgram( this.program );
                    var uniformCount = gl.getProgramParameter( this.program, gl.ACTIVE_UNIFORMS );
                    for ( var i = 0; i < uniformCount; i++ ) {
                        var uniformName = gl.getActiveUniform( this.program, i ).name;
                        this.uniforms[ uniformName ] = gl.getUniformLocation( this.program, uniformName );
                    }
                }
                GLProgram.prototype.bind = function() { gl.useProgram( this.program ); };
        
                function compileShader( type, source ) {
                    var shader = gl.createShader( type );
                    gl.shaderSource( shader, source );
                    gl.compileShader( shader );
                    if ( !gl.getShaderParameter( shader, gl.COMPILE_STATUS ) ) throw gl.getShaderInfoLog( shader );
                    return shader;
                }
        
                function initFramebuffers() {
                    textureWidth = gl.drawingBufferWidth >> config.TEXTURE_DOWNSAMPLE;
                    textureHeight = gl.drawingBufferHeight >> config.TEXTURE_DOWNSAMPLE;
                    var iFormat = ext.internalFormat, iFormatRG = ext.internalFormatRG, formatRG = ext.formatRG, texType = ext.texType;
                    density = createDoubleFBO( 0, textureWidth, textureHeight, iFormat, gl.RGBA, texType, support_linear_float ? gl.LINEAR : gl.NEAREST );
                    velocity = createDoubleFBO( 2, textureWidth, textureHeight, iFormatRG, formatRG, texType, support_linear_float ? gl.LINEAR : gl.NEAREST );
                    divergence = createFBO( 4, textureWidth, textureHeight, iFormatRG, formatRG, texType, gl.NEAREST );
                    curl = createFBO( 5, textureWidth, textureHeight, iFormatRG, formatRG, texType, gl.NEAREST );
                    pressure = createDoubleFBO( 6, textureWidth, textureHeight, iFormatRG, formatRG, texType, gl.NEAREST );
                }
        
                function createFBO( texId, w, h, internalFormat, format, type, param ) {
                    gl.activeTexture( gl.TEXTURE0 + texId );
                    var texture = gl.createTexture();
                    gl.bindTexture( gl.TEXTURE_2D, texture );
                    gl.texParameteri( gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, param );
                    gl.texParameteri( gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, param );
                    gl.texParameteri( gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE );
                    gl.texParameteri( gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE );
                    gl.texImage2D( gl.TEXTURE_2D, 0, internalFormat, w, h, 0, format, type, null );
                    var fbo = gl.createFramebuffer();
                    gl.bindFramebuffer( gl.FRAMEBUFFER, fbo );
                    gl.framebufferTexture2D( gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, texture, 0 );
                    gl.viewport( 0, 0, w, h );
                    gl.clear( gl.COLOR_BUFFER_BIT );
                    return [ texture, fbo, texId ];
                }
        
                function createDoubleFBO( texId, w, h, internalFormat, format, type, param ) {
                    var fbo1 = createFBO( texId, w, h, internalFormat, format, type, param );
                    var fbo2 = createFBO( texId + 1, w, h, internalFormat, format, type, param );
                    return { get first() { return fbo1; }, get second() { return fbo2; }, swap: function() { var temp = fbo1; fbo1 = fbo2; fbo2 = temp; } };
                }
        
                var blit; 
        
                function triggerVerticalBurst(xPercent, color) {
                    var currentPower = burstPower;
                    var numNeedles = burstLayers; 
                    

                    var xBase = canvas.width * xPercent; 
                    var y = canvas.height * 0.98; 
                    for (var i = 0; i < numNeedles; i++) {
                        var xOffset = (i - (numNeedles - 1) / 2) * (5 * dpr); 
                        splat(xBase + xOffset, y, 0, -currentPower, color);
                    }
                }
                function resizeCanvas() {
                    const dpr = window.devicePixelRatio || 1;
                    const physicalWidth  = Math.floor(window.innerWidth * dpr);
                    const physicalHeight = Math.floor(window.innerHeight * dpr);
                
                    if (canvas.width !== physicalWidth || canvas.height !== physicalHeight) {
                        canvas.width  = physicalWidth;
                        canvas.height = physicalHeight;
                        if(typeof initFramebuffers === "function") initFramebuffers();
                    }
                }
        
                function splat(x, y, dx, dy, color) {
                    splatProgram.bind();
                    gl.uniform1f(splatProgram.uniforms.aspectRatio, textureWidth / textureHeight);
                    gl.uniform2f(splatProgram.uniforms.point, x / canvas.width, 1.0 - (y / canvas.height));
                    gl.uniform1f(splatProgram.uniforms.radius, config.SPLAT_RADIUS);
                
                    gl.viewport(0, 0, textureWidth, textureHeight);
                    gl.uniform1i(splatProgram.uniforms.uTarget, velocity.first[2]);
                    gl.uniform3f(splatProgram.uniforms.color, dx, -dy, 1.0); 
                    blit(velocity.second[1]);
                    velocity.swap();
                    gl.uniform1i(splatProgram.uniforms.uTarget, density.first[2]);
                    gl.uniform3f(splatProgram.uniforms.color, 
                        color[0] * config.COLOR_DENSITY, 
                        color[1] * config.COLOR_DENSITY, 
                        color[2] * config.COLOR_DENSITY
                    );
                    blit(density.second[1]);
                    density.swap();
                }
        
                function update() {
                    var dt = Math.min((Date.now() - lastTime) / 1000, 0.016);
                    lastTime = Date.now();
                    for (var n in activeKeys) { if (activeKeys[n].active) triggerVerticalBurst(activeKeys[n].x, activeKeys[n].color); }
                    gl.viewport(0, 0, textureWidth, textureHeight);
                    advectionProgram.bind();
                    gl.uniform2f( advectionProgram.uniforms.texelSize, 1.0 / textureWidth, 1.0 / textureHeight );
                    gl.uniform1i( advectionProgram.uniforms.uVelocity, velocity.first[ 2 ] );
                    gl.uniform1i( advectionProgram.uniforms.uSource, velocity.first[ 2 ] );
                    gl.uniform1f( advectionProgram.uniforms.dt, dt );
                    gl.uniform1f( advectionProgram.uniforms.dissipation, config.VELOCITY_DISSIPATION );
                    blit( velocity.second[ 1 ] );
                    velocity.swap();
                    gl.uniform1i( advectionProgram.uniforms.uVelocity, velocity.first[ 2 ] );
                    gl.uniform1i( advectionProgram.uniforms.uSource, density.first[ 2 ] );
                    gl.uniform1f( advectionProgram.uniforms.dissipation, config.DENSITY_DISSIPATION );
                    blit( density.second[ 1 ] );
                    density.swap();
                    curlProgram.bind();
                    gl.uniform2f( curlProgram.uniforms.texelSize, 1.0 / textureWidth, 1.0 / textureHeight );
                    gl.uniform1i( curlProgram.uniforms.uVelocity, velocity.first[ 2 ] );
                    blit( curl[ 1 ] );
                    vorticityProgram.bind();
                    gl.uniform2f( vorticityProgram.uniforms.texelSize, 1.0 / textureWidth, 1.0 / textureHeight );
                    gl.uniform1i( vorticityProgram.uniforms.uVelocity, velocity.first[ 2 ] );
                    gl.uniform1i( vorticityProgram.uniforms.uCurl, curl[ 2 ] );
                    gl.uniform1f( vorticityProgram.uniforms.curl, config.CURL );
                    gl.uniform1f( vorticityProgram.uniforms.dt, dt );
                    blit( velocity.second[ 1 ] );
                    velocity.swap();
                    divergenceProgram.bind();
                    gl.uniform2f( divergenceProgram.uniforms.texelSize, 1.0 / textureWidth, 1.0 / textureHeight );
                    gl.uniform1i( divergenceProgram.uniforms.uVelocity, velocity.first[ 2 ] );
                    blit( divergence[ 1 ] );
                    clearProgram.bind();
                    var pTex = pressure.first[ 2 ];
                    gl.activeTexture( gl.TEXTURE0 + pTex );
                    gl.bindTexture( gl.TEXTURE_2D, pressure.first[ 0 ] );
                    gl.uniform1i( clearProgram.uniforms.uTexture, pTex );
                    gl.uniform1f( clearProgram.uniforms.value, config.PRESSURE_DISSIPATION );
                    blit( pressure.second[ 1 ] );
                    pressure.swap();
                    pressureProgram.bind();
                    gl.uniform2f( pressureProgram.uniforms.texelSize, 1.0 / textureWidth, 1.0 / textureHeight );
                    gl.uniform1i( pressureProgram.uniforms.uDivergence, divergence[ 2 ] );
                    for ( var _i = 0; _i < config.PRESSURE_ITERATIONS; _i++ ) {
                        gl.bindTexture( gl.TEXTURE_2D, pressure.first[ 0 ] );
                        gl.uniform1i( pressureProgram.uniforms.uPressure, pressure.first[2] );
                        blit( pressure.second[ 1 ] );
                        pressure.swap();
                    }
                    gradienSubtractProgram.bind();
                    gl.uniform2f( gradienSubtractProgram.uniforms.texelSize, 1.0 / textureWidth, 1.0 / textureHeight );
                    gl.uniform1i( gradienSubtractProgram.uniforms.uPressure, pressure.first[ 2 ] );
                    gl.uniform1i( gradienSubtractProgram.uniforms.uVelocity, velocity.first[ 2 ] );
                    blit( velocity.second[ 1 ] );
                    velocity.swap();
                    gl.viewport(0, 0, gl.drawingBufferWidth, gl.drawingBufferHeight);
                    displayProgram.bind();
                    gl.uniform1i(displayProgram.uniforms.uTexture, density.first[2]);
                    blit(null);
                    requestAnimationFrame(update);
                }
        
                window.onload = function() {
                    var ctxObj = getWebGLContext(canvas);
                    gl = ctxObj.gl;
                    ext = ctxObj.ext;
                    support_linear_float = ctxObj.support_linear_float;
                    
                    var baseVertexShader = compileShader( gl.VERTEX_SHADER, 'precision highp float; attribute vec2 aPosition; varying vec2 vUv; varying vec2 vL; varying vec2 vR; varying vec2 vT; varying vec2 vB; uniform vec2 texelSize; void main () { vUv = aPosition * 0.5 + 0.5; vL = vUv - vec2(texelSize.x, 0.0); vR = vUv + vec2(texelSize.x, 0.0); vT = vUv + vec2(0.0, texelSize.y); vB = vUv - vec2(0.0, texelSize.y); gl_Position = vec4(aPosition, 0.0, 1.0); }' );
                    var clearShader = compileShader( gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; uniform sampler2D uTexture; uniform float value; void main () { gl_FragColor = value * texture2D(uTexture, vUv); }' );
                    var displayShader = compileShader( gl.FRAGMENT_SHADER, \`
                        precision highp float; 
                        varying vec2 vUv; 
                        uniform sampler2D uTexture; 
                        void main () { 
                            vec4 col = texture2D(uTexture, vUv);
                            float alpha = max(col.r, max(col.g, col.b));
                            gl_FragColor = vec4(col.rgb, alpha); 
                        }
                    \`);
                    var splatShader = compileShader(gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; uniform sampler2D uTarget; uniform float aspectRatio; uniform vec3 color; uniform vec2 point; uniform float radius; void main () { vec2 p = vUv - point.xy; p.x *= aspectRatio; vec3 splat = exp(-dot(p, p) / radius) * color; vec3 base = texture2D(uTarget, vUv).xyz; gl_FragColor = vec4(base + splat, 1.0); }');
                    var advectionManualFilteringShader = compileShader( gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; uniform sampler2D uVelocity; uniform sampler2D uSource; uniform vec2 texelSize; uniform float dt; uniform float dissipation; vec4 bilerp (in sampler2D sam, in vec2 p) { vec4 st; st.xy = floor(p - 0.5) + 0.5; st.zw = st.xy + 1.0; vec4 uv = st * texelSize.xyxy; vec4 a = texture2D(sam, uv.xy); vec4 b = texture2D(sam, uv.zy); vec4 c = texture2D(sam, uv.xw); vec4 d = texture2D(sam, uv.zw); vec2 f = p - st.xy; return mix(mix(a, b, f.x), mix(c, d, f.x), f.y); } void main () { vec2 coord = gl_FragCoord.xy - dt * texture2D(uVelocity, vUv).xy; gl_FragColor = dissipation * bilerp(uSource, coord); gl_FragColor.a = 1.0; }' );
                    var advectionShader = compileShader( gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; uniform sampler2D uVelocity; uniform sampler2D uSource; uniform vec2 texelSize; uniform float dt; uniform float dissipation; void main () { vec2 coord = vUv - dt * texture2D(uVelocity, vUv).xy * texelSize; gl_FragColor = dissipation * texture2D(uSource, coord); }' );
                    var divergenceShader = compileShader( gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; varying vec2 vL; varying vec2 vR; varying vec2 vT; varying vec2 vB; uniform sampler2D uVelocity; vec2 sampleVelocity (in vec2 uv) { vec2 multiplier = vec2(1.0, 1.0); if (uv.x < 0.0) { uv.x = 0.0; multiplier.x = -1.0; } if (uv.x > 1.0) { uv.x = 1.0; multiplier.x = -1.0; } if (uv.y < 0.0) { uv.y = 0.0; multiplier.y = -1.0; } if (uv.y > 1.0) { uv.y = 1.0; multiplier.y = -1.0; } return multiplier * texture2D(uVelocity, uv).xy; } void main () { float L = sampleVelocity(vL).x; float R = sampleVelocity(vR).x; float T = sampleVelocity(vT).y; float B = sampleVelocity(vB).y; float div = 0.5 * (R - L + T - B); gl_FragColor = vec4(div, 0.0, 0.0, 1.0); }' );
                    var curlShader = compileShader( gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; varying vec2 vL; varying vec2 vR; varying vec2 vT; varying vec2 vB; uniform sampler2D uVelocity; void main () { float L = texture2D(uVelocity, vL).y; float R = texture2D(uVelocity, vR).y; float T = texture2D(uVelocity, vT).x; float B = texture2D(uVelocity, vB).x; float vorticity = R - L - T + B; gl_FragColor = vec4(vorticity, 0.0, 0.0, 1.0); }' );
                    var vorticityShader = compileShader( gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; varying vec2 vL; varying vec2 vR; varying vec2 vT; varying vec2 vB; uniform sampler2D uVelocity; uniform sampler2D uCurl; uniform float curl; uniform float dt; void main () { float L = texture2D(uCurl, vL).y; float R = texture2D(uCurl, vR).y; float T = texture2D(uCurl, vT).x; float B = texture2D(uCurl, vB).x; float C = texture2D(uCurl, vUv).x; vec2 force = vec2(abs(T) - abs(B), abs(R) - abs(L)); force *= 1.0 / length(force + 0.00001) * curl * C; vec2 vel = texture2D(uVelocity, vUv).xy; gl_FragColor = vec4(vel + force * dt, 0.0, 1.0); }' );
                    var pressureShader = compileShader( gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; varying vec2 vL; varying vec2 vR; varying vec2 vT; varying vec2 vB; uniform sampler2D uPressure; uniform sampler2D uDivergence; vec2 boundary (in vec2 uv) { uv = min(max(uv, 0.0), 1.0); return uv; } void main () { float L = texture2D(uPressure, boundary(vL)).x; float R = texture2D(uPressure, boundary(vR)).x; float T = texture2D(uPressure, boundary(vT)).x; float B = texture2D(uPressure, boundary(vB)).x; float C = texture2D(uPressure, vUv).x; float divergence = texture2D(uDivergence, vUv).x; float pressure = (L + R + B + T - divergence) * 0.25; gl_FragColor = vec4(pressure, 0.0, 0.0, 1.0); }' );
                    var gradientSubtractShader = compileShader( gl.FRAGMENT_SHADER, 'precision highp float; varying vec2 vUv; varying vec2 vL; varying vec2 vR; varying vec2 vT; varying vec2 vB; uniform sampler2D uPressure; uniform sampler2D uVelocity; vec2 boundary (in vec2 uv) { uv = min(max(uv, 0.0), 1.0); return uv; } void main () { float L = texture2D(uPressure, boundary(vL)).x; float R = texture2D(uPressure, boundary(vR)).x; float T = texture2D(uPressure, boundary(vT)).x; float B = texture2D(uPressure, boundary(vB)).x; vec2 velocity = texture2D(uVelocity, vUv).xy; velocity.xy -= vec2(R - L, T - B); gl_FragColor = vec4(velocity, 0.0, 1.0); }' );
        
                    initFramebuffers();
                    resizeCanvas();
        
                    clearProgram = new GLProgram(baseVertexShader, clearShader);
                    displayProgram = new GLProgram(baseVertexShader, displayShader);
                    splatProgram = new GLProgram(baseVertexShader, splatShader);
                    advectionProgram = new GLProgram(baseVertexShader, support_linear_float ? advectionShader : advectionManualFilteringShader);
                    divergenceProgram = new GLProgram(baseVertexShader, divergenceShader);
                    curlProgram = new GLProgram(baseVertexShader, curlShader);
                    vorticityProgram = new GLProgram(baseVertexShader, vorticityShader);
                    pressureProgram = new GLProgram(baseVertexShader, pressureShader);
                    gradienSubtractProgram = new GLProgram(baseVertexShader, gradientSubtractShader);
        
                    blit = (function () {
                        gl.bindBuffer( gl.ARRAY_BUFFER, gl.createBuffer() );
                        gl.bufferData( gl.ARRAY_BUFFER, new Float32Array( [ -1, -1, -1, 1, 1, 1, 1, -1 ] ), gl.STATIC_DRAW );
                        gl.bindBuffer( gl.ELEMENT_ARRAY_BUFFER, gl.createBuffer() );
                        gl.bufferData( gl.ELEMENT_ARRAY_BUFFER, new Uint16Array( [ 0, 1, 2, 0, 2, 3 ] ), gl.STATIC_DRAW );
                        gl.vertexAttribPointer( 0, 2, gl.FLOAT, false, 0, 0 );
                        gl.enableVertexAttribArray( 0 );
                        return function ( destination ) {
                            gl.bindFramebuffer( gl.FRAMEBUFFER, destination );
                            gl.drawElements( gl.TRIANGLES, 6, gl.UNSIGNED_SHORT, 0 );
                        };
                    })();
        
                    canvas.width = window.innerWidth;
                    canvas.height = window.innerHeight;
                    window.addEventListener('resize', resizeCanvas);
                    update();
                };
            </script>
        </body>
        </html>
                `);
            }
        }
    }

    Component {
        id: cssFireComponent

        WebEngineView {
            id: cssFireView
            anchors.fill: parent
            backgroundColor: "transparent"
            enabled: false
            z: 10
            property bool isReady: false

            onLoadingChanged: (req) => {
                if(req.status === WebEngineView.LoadSucceededStatus) {
                    isReady = true;
                    let kList = Object.keys(keys);
                    cssFireView.runJavaScript("initWorld(" + kList.length + ");");
                }
            }

            Component.onCompleted: loadHtml(fireHtmlSource)

            readonly property string fireHtmlSource: `
    <!DOCTYPE html>
    <html>
    <head>
        <style>
            body { background: transparent; margin: 0; overflow: hidden; width: 100vw; height: 100vh; }
            canvas { width: 100%; height: 100%; }
        </style>
    </head>
    <body>
        <canvas id="fireCanvas"></canvas>
        <script>
            const canvas = document.getElementById('fireCanvas');
            const ctx = canvas.getContext('2d', { alpha: true });
            let fires = [];
            let particles = [];
            
            // Dynamic Colors
            let colBase = { r: 255, g: 200, b: 50 }; // Inner
            let colEdge = { r: 255, g: 80, b: 0 };   // Outer
    
            window.updateColors = function(hexInner, hexOuter) {
                const parse = (hex) => {
                    let c = hex.startsWith('#') ? hex.substring(1) : hex;
                    return {
                        r: parseInt(c.substring(0, 2), 16),
                        g: parseInt(c.substring(2, 4), 16),
                        b: parseInt(c.substring(4, 6), 16)
                    };
                };
                colBase = parse(hexInner);
                colEdge = parse(hexOuter);
            };
            window.updateGeneralSettings = function(maxH, speed) {
                // We convert the slider value (500-5000) to a usable increment (0.01-0.1)
                let scaledSpeed = speed / 50000; 
                
                // Update the "global" setting for new particles
                window.globalClimb = scaledSpeed;
                window.globalLimit = maxH / 100.0;
            
                // Force update all existing fire objects immediately
                fires.forEach(f => {
                    f.limit = window.globalLimit;
                    f.climb = window.globalClimb;
                });
            };
    
            function resize() {
                canvas.width = window.innerWidth;
                canvas.height = window.innerHeight;
            }
            window.onresize = resize;
            resize();
    
            window.initWorld = function(count) {
                for(let i = 0; i < count; i++) {
                    fires[i] = { x: 0, y: 0, active: false, growth: 0, limit: 0.7, climb: 0.02 };
                }
                requestAnimationFrame(updateLoop);
            };
    
            window.updateSync = function(idx, x, y, isDown, climbSpeed, maxH) {
                let f = fires[idx];
                if(!f) return;
                f.active = !!isDown;
                f.x = x; f.y = y;
                f.climb = climbSpeed || 0.04;
                f.limit = (maxH / 100.0) || 0.7;
            };
    
            function updateLoop() {
                ctx.clearRect(0, 0, canvas.width, canvas.height);
                ctx.globalCompositeOperation = 'screen';
                
                fires.forEach(f => {
                    if(f.active) {
                        // Use f.climb which is now controlled by your QML slider!
                        f.growth = Math.min(f.limit, f.growth + f.climb);
                        
                        for(let i=0; i<2; i++) {
                            particles.push({
                                x: f.x + (Math.random() - 0.5) * 10,
                                y: f.y,
                                vx: (Math.random() - 0.5) * 0.8,
                                // The particles rise faster if growth is high
                                vy: -(Math.random() * 2 + 2) * (0.6 + f.growth * 2.5),
                                life: 1.0,
                                size: Math.random() * 10 + 8
                            });
                        }
                    } else { 
                        // Shrink speed - we can make this responsive too
                        f.growth = Math.max(0, f.growth - 0.1); 
                    }
                });
    
                for (let i = particles.length - 1; i >= 0; i--) {
                    let p = particles[i];
                    p.x += p.vx; p.y += p.vy;
                    p.life -= 0.03; p.size *= 0.97;
    
                    if (p.life <= 0) { particles.splice(i, 1); continue; }
    
                    // Dynamic Color Interpolation
                    // We mix between your Inner Color and Outer Color based on particle life
                    let r = Math.floor(colEdge.r + (colBase.r - colEdge.r) * p.life);
                    let g = Math.floor(colEdge.g + (colBase.g - colEdge.g) * p.life);
                    let b = Math.floor(colEdge.b + (colBase.b - colEdge.b) * p.life);
                    let alpha = p.life * 0.7;
    
                    ctx.beginPath();
                    let grad = ctx.createRadialGradient(p.x, p.y, 0, p.x, p.y, p.size);
                    grad.addColorStop(0, "rgba("+r+","+g+","+b+","+alpha+")");
                    grad.addColorStop(1, "rgba("+colEdge.r+","+colEdge.g+","+colEdge.b+",0)");
                    
                    ctx.fillStyle = grad;
                    ctx.arc(p.x, p.y, p.size, 0, Math.PI * 2);
                    ctx.fill();
                }
                requestAnimationFrame(updateLoop);
            }
        </script>
    </body>
    </html>
    `
        }
    }

    Loader {
        id: activeModuleLoader
        anchors.fill: parent
        z: 0
        sourceComponent: {
            if (visualMode === 0) return candleComponent;
            if (visualMode === 2) return flameComponent;
            if (visualMode === 3) return smokeComponent;
            if (visualMode === 4) return cssFireComponent;
            return null;
        }
    }

    // --- UNIFIED SETTINGS ---
    Rectangle {
        id: settingsPanel
        visible: false; anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 10
        width: 300; height: 550; color: "#EE111111"; radius: 10; z: 100; border.color: "#444"

        Flickable {
            anchors.fill: parent; contentHeight: menuCol.height + 40; clip: true
            Column {
                id: menuCol; anchors.fill: parent; anchors.margins: 15; spacing: 10
                Text { text: "MASTER CONTROL"; color: "white"; font.bold: true; font.pixelSize: 16 }
                RowLayout {
                    width: parent.width
                    Button { text: "BG: " + (bgEnabled ? "ON" : "OFF"); Layout.fillWidth: true; onClicked: bgEnabled = !bgEnabled }
                    Button {
                        text: "MODE: " + modeNames[visualMode]
                        Layout.fillWidth: true
                        onClicked: volumetricGod.nextMode()
                    }
                }
                Column {
                    visible: bgEnabled; width: parent.width; spacing: 8
                    Rectangle { height: 1; width: parent.width; color: "#333" }
                    Text { text: "FIRE BACKGROUND"; color: "#ff8800"; font.bold: true }
                    Label { text: "Max Height: " + fireMaxHeight + "%"; color: "white" }
                    Slider { width: 240; from: 5; to: 100; value: fireMaxHeight; onMoved: fireMaxHeight = value }
                    Button { text: "Fire Color"; onClicked: { activeTarget = "fire"; generalColorPicker.open() } }
                }
                Column {
                    visible: visualMode === 0; width: parent.width; spacing: 8
                    Rectangle { height: 1; width: parent.width; color: "#333" }
                    Text { text: "VOLUMETRIC CANDLES"; color: "#00ccff"; font.bold: true }
                    CheckBox {
                        text: "Short Mode"; checked: shortCandles;
                        onToggled: { shortCandles = checked; syncCandlesStyles(); }
                    }
                    Label { text: "Max Height: " + candleMaxHeight + "%"; color: "white" }
                    Slider {
                        width: 240; from: 10; to: 100; value: candleMaxHeight;
                        onMoved: { candleMaxHeight = value; syncCandlesStyles(); }
                    }
                    Label { text: "Climb Speed"; color: "white" }
                    Slider {
                        width: 240; from: 0.005; to: 0.1; value: climbSpeed;
                        onMoved: { climbSpeed = value; syncCandlesStyles(); }
                    }
                    Text { text: "Colors"; color: "white"; font.pixelSize: 10 }
                    Grid {
                        columns: 2; spacing: 5
                        ColorBtn { label: "Wax Top"; target: "waxTop"; cVal: waxTop }
                        ColorBtn { label: "Wax Base"; target: "waxBottom"; cVal: waxBottom }
                        ColorBtn { label: "Flame"; target: "flameColor"; cVal: flameColor }
                        ColorBtn { label: "Glow"; target: "glowColor"; cVal: glowColor }
                    }
                }
                Column {
                    visible: visualMode === 2; width: parent.width; spacing: 8
                    Text { text: "FLUENT FLAME SETTINGS"; color: "#ff4500"; font.bold: true }

                    Label { text: "Max Flame Height: " + fireMaxHeight + "%"; color: "white" }
                    Slider {
                        width: 240; from: 10; to: 90; value: fireMaxHeight
                        onMoved: { fireMaxHeight = value; syncFlameParams(); }
                    }

                    Grid {
                        columns: 2; spacing: 5
                        ColorBtn { label: "Inner"; target: "flameInner"; cVal: flameInner }
                        ColorBtn { label: "Mid";   target: "flameMid";   cVal: flameMid }
                        ColorBtn { label: "Outer"; target: "flameOuter"; cVal: flameOuter }
                        ColorBtn { label: "Glow Light"; target: "flameGlowColor"; cVal: flameGlowColor }
                    }
                }
                Column {
                    visible: visualMode === 3; width: parent.width; spacing: 8
                    Text { text: "SMOKE PHYSICS"; color: "#00ffcc"; font.bold: true }

                    RowLayout {
                        Label { text: "Texture Downsample:"; color: "white"; Layout.fillWidth: true }
                        TextField {
                            text: mode3SMOKE_TEXTURE_DOWNSAMPLE.toString(); width: 60;
                            onEditingFinished: { mode3SMOKE_TEXTURE_DOWNSAMPLE = parseInt(text); syncSmokePhysics(); }
                        }
                    }
                    RowLayout {
                        Label { text: "Curl:"; color: "white"; Layout.fillWidth: true }
                        TextField {
                            text: mode3SMOKE_CURL.toString(); width: 60;
                            onEditingFinished: { mode3SMOKE_CURL = parseFloat(text); syncSmokePhysics(); }
                        }
                    }
                    RowLayout {
                        Label { text: "Velocity Dissipation:"; color: "white"; Layout.fillWidth: true }
                        TextField {
                            text: mode3SMOKE_VELOCITY_DISSIPATION.toString(); width: 60;
                            onEditingFinished: { mode3SMOKE_VELOCITY_DISSIPATION = parseFloat(text); syncSmokePhysics(); }
                        }
                    }
                    RowLayout {
                        Label { text: "Density Dissipation:"; color: "white"; Layout.fillWidth: true }
                        TextField {
                            text: mode3SMOKE_DENSITY_DISSIPATION.toString(); width: 60;
                            onEditingFinished: { mode3SMOKE_DENSITY_DISSIPATION = parseFloat(text); syncSmokePhysics(); }
                        }
                    }
                    RowLayout {
                        Label { text: "Pressure Dissipation:"; color: "white"; Layout.fillWidth: true }
                        TextField {
                            text: mode3SMOKE_PRESSURE_DISSIPATION.toString(); width: 60;
                            onEditingFinished: { mode3SMOKE_PRESSURE_DISSIPATION = parseFloat(text); syncSmokePhysics(); }
                        }
                    }
                    RowLayout {
                        Label { text: "Pressure Iterations:"; color: "white"; Layout.fillWidth: true }
                        TextField {
                            text: mode3SMOKE_PRESSURE_ITERATIONS.toString(); width: 60;
                            onEditingFinished: { mode3SMOKE_PRESSURE_ITERATIONS = parseInt(text); syncSmokePhysics(); }
                        }
                    }
                    RowLayout {
                        Label { text: "Splat Radius:"; color: "white"; Layout.fillWidth: true }
                        TextField {
                            text: mode3SMOKE_SPLAT_RADIUS.toString(); width: 60;
                            onEditingFinished: { mode3SMOKE_SPLAT_RADIUS = parseInt(text); syncSmokePhysics(); }
                        }
                    }
                    Label { text: "Power: " + mode3SMOKE_Power; color: "white" }
                    Slider { from: 100; to: 5000; value: mode3SMOKE_Power; onMoved: { mode3SMOKE_Power = value; syncSmokePhysics(); }}

                    Label { text: "Layers: " + mode3SMOKE_Layers; color: "white" }
                    Slider { from: 1; to: 10; stepSize: 1; value: mode3SMOKE_Layers; onMoved: { mode3SMOKE_Layers = value; syncSmokePhysics(); }}
                    Label { text: "ColourDensity: " + mode3SMOKE_ColourDensity; color: "white" }
                    Slider { from: 1; to: 5; stepSize: 0.1; value: mode3SMOKE_ColourDensity; onMoved: { mode3SMOKE_ColourDensity = value; syncSmokePhysics(); }}

                    Button {
                        text: "Apply Physics Sync"; width: parent.width
                        onClicked: syncSmokePhysics()
                    }
                }
                Column {
    visible: visualMode === 4; width: parent.width; spacing: 8
    Text { text: "SIMPLE FLAME SETTINGS"; color: "#ffcc00"; font.bold: true }

    // --- Max Height Slider ---
    Label { text: "Max Height: " + simpleFlameMaxHeight + "%"; color: "white" }
    Slider {
        width: 240; from: 10; to: 100; value: simpleFlameMaxHeight
        onMoved: {
            simpleFlameMaxHeight = value;
            syncSimpleFlameSettings();
        }
    }

    // --- Climb Speed Slider ---
    Label { text: "Growth Speed: " + Math.round(simpleFlameClimbSpeed); color: "white" }
    Slider {
        width: 240; from: 500; to: 5000; value: simpleFlameClimbSpeed
        onMoved: {
            simpleFlameClimbSpeed = value;
            syncSimpleFlameSettings();
        }
    }

    // --- Colors ---
    Grid {
        columns: 2; spacing: 5
        ColorBtn { label: "Inner"; target: "simpleFlameInner"; cVal: simpleFlameInner }
        ColorBtn { label: "Outer"; target: "simpleFlameOuter"; cVal: simpleFlameOuter }
    }
}
                Button { text: "CLOSE"; width: parent.width; onClicked: settingsPanel.visible = false }
            }
        }
    }

    component ColorBtn: Button {
        property string label: ""; property string target: ""; property color cVal: "white"
        width: 130; height: 30
        contentItem: Row {
            spacing: 5; anchors.centerIn: parent
            Rectangle { width: 12; height: 12; color: cVal; border.color: "white" }
            Text { text: label; color: "white"; font.pixelSize: 10 }
        }
        onClicked: { activeTarget = target; generalColorPicker.open() }
    }
    Rectangle {
        anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 10
        width: 35; height: 35; radius: 5; color: "#44ffffff"; z: 101
        Text { text: "⚙"; color: "white"; anchors.centerIn: parent; font.pixelSize: 20 }
        MouseArea { anchors.fill: parent; onClicked: settingsPanel.visible = !settingsPanel.visible }
    }

}