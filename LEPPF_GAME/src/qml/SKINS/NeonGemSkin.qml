import QtQuick 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

PianoSkinInterface {
    id: skinRoot
    pluginName: "3D Neon Synthwave"
    category: "3D Environments"

    property bool pageReady: false

    // 1. INCOMING: QML tells the 3D Skin to press a key
    function onNoteEvent(note, isPressed) {
        if (pageReady) {
            view.runJavaScript(`externalNote('${note}', ${isPressed})`);
        }
    }

    Component.onCompleted: {
        view.loadHtml(htmlContent, "https://localhost/");
    }

    onShowSettingsChanged: {
        if (pageReady) {
            let action = showSettings ? "block" : "none";
            let script = "document.getElementById('overlay').style.display = '" + action + "';";
            if (!showSettings) {
                script += "if (typeof cameraLocked !== 'undefined' && !cameraLocked) { document.getElementById('btnLock').click(); }";
            }
            view.runJavaScript(script);
        }
    }

    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "#020005"
        settings.showScrollBars: false

        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus) {
                skinRoot.pageReady = true;
                let script = "document.getElementById('overlay').style.display = '" + (skinRoot.showSettings ? "block" : "none") + "';";
                if (!skinRoot.showSettings) {
                    script += "if (typeof cameraLocked !== 'undefined' && !cameraLocked) { document.getElementById('btnLock').click(); }";
                }
                view.runJavaScript(script);
            }
        }
    }

    // 2. OUTGOING: 3D Skin tells QML a key was clicked
    Connections {
        target: view
        function onJavaScriptConsoleMessage(level, message, lineNumber, sourceID) {
            let msgStr = String(message).valueOf();

            if (msgStr.startsWith("WEB_NOTE_ON:")) {
                let cleanNote = msgStr.split(":")[1].trim();
                if (typeof backend !== "undefined" && backend) backend.note_on(cleanNote);
                if (typeof root !== "undefined" && root) root.broadcastNote(cleanNote, true);
            }
            else if (msgStr.startsWith("WEB_NOTE_OFF:")) {
                let cleanNote = msgStr.split(":")[1].trim();
                if (typeof backend !== "undefined" && backend) backend.note_off(cleanNote);
                if (typeof root !== "undefined" && root) root.broadcastNote(cleanNote, false);
            }
            else {
                console.log("[WebEngine JS Line " + lineNumber + "]:", msgStr);
            }
        }
    }

    property string htmlContent: `<!DOCTYPE html><html><head><meta charset='utf-8'>
<style>
    * { margin:0; padding:0; box-sizing:border-box; }
    html, body { width:100%; height:100%; overflow:hidden; background: radial-gradient(circle at bottom, #110022 0%, #000000 100%); }
    canvas { display: block; outline: none; }
    
    /* Cyberpunk UI Styling */
    #overlay { position:absolute; top:15px; left:20px; color:#00ffff; font-family:monospace; font-size:13px; z-index:100; text-shadow: 0 0 5px #00ffff; }
    .btn { background:rgba(0, 20, 40, 0.8); color:#00ffff; border:1px solid #00ffff; padding:6px 10px; cursor:pointer; border-radius:2px; font-family:monospace; text-transform:uppercase; box-shadow: 0 0 8px rgba(0,255,255,0.3); transition: 0.2s; }
    .btn:hover { background:#00ffff; color:#000; box-shadow: 0 0 15px #00ffff; }
    select, label { background:rgba(0, 20, 40, 0.8); color:#fff; padding:6px; font-family:monospace; border:1px solid #ff00ff; border-radius:2px; cursor:pointer; margin-left:5px; text-shadow: none; }
</style>
</head><body>

<div id="overlay">
    <button id="btnLock" class="btn">Camera: UNLOCKED</button>
    <button id="btnModel" class="btn">Model: Data Crystals</button>
    <label style="color:#ff00ff"><input type="checkbox" id="chkLabels"> Matrix Labels</label>
    <br><span id="hint" style="color:#888; display:inline-block; margin-top:10px;">Sys Admin: Left-Drag=Pan | Right-Drag=Rotate | Scroll=Zoom</span>
</div>
<canvas id='threeCanvas'></canvas>

<script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'></script>
<script src='https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/controls/OrbitControls.js'></script>
<script>

// --- SCENE SETUP ---
const canvas = document.getElementById('threeCanvas');
const renderer = new THREE.WebGLRenderer({canvas: canvas, antialias: true, alpha: true});
renderer.setPixelRatio(window.devicePixelRatio);
renderer.shadowMap.enabled = true;
renderer.shadowMap.type = THREE.PCFSoftShadowMap;

const scene = new THREE.Scene();
// Cyberpunk Fog
scene.fog = new THREE.FogExp2(0x020005, 0.0008);

const cam = new THREE.PerspectiveCamera(45, window.innerWidth/window.innerHeight, 1, 5000);
cam.position.set(0, 350, 500);

const controls = new THREE.OrbitControls(cam, renderer.domElement);
controls.enableDamping = true;
controls.dampingFactor = 0.08; 
controls.maxPolarAngle = Math.PI / 2.05; // Let them look almost completely flat
controls.mouseButtons = { LEFT: THREE.MOUSE.PAN, MIDDLE: THREE.MOUSE.DOLLY, RIGHT: THREE.MOUSE.ROTATE };

// --- LIGHTING ---
scene.add(new THREE.AmbientLight(0x111122, 1.5));
const neonBlue = new THREE.DirectionalLight(0x00ffff, 0.8);
neonBlue.position.set(-300, 200, 200);
neonBlue.castShadow = true;
scene.add(neonBlue);

const neonPink = new THREE.DirectionalLight(0xff00ff, 0.6);
neonPink.position.set(300, -100, -200);
scene.add(neonPink);

// --- ENVIRONMENT ---
// Infinite Tron-style Grid
const gridHelper = new THREE.GridHelper(4000, 100, 0xff00ff, 0x003366);
gridHelper.position.y = -30;
scene.add(gridHelper);

// --- PIANO GENERATION ---
const MIDI_MIN = 21, MIDI_MAX = 108;
const PCN = ['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'];
const BLACK_PCS = new Set([1,3,6,8,10]);

function midiToName(m) { return PCN[((m%12)+12)%12] + (Math.floor(m/12)-1); }
function isBlack(m) { return BLACK_PCS.has(((m%12)+12)%12); }
function whitesBefore(m) { let c=0; for(let i=MIDI_MIN;i<m;i++) if(!isBlack(i)) c++; return c; }

const WW=20, WD=140, WH=16, BW=11, BD=85, BH=14;
const PIANO_W = 52 * WW;

const pianoGroup = new THREE.Group();
scene.add(pianoGroup);

// The base the keys sit on (Dark metal)
const base = new THREE.Mesh(
    new THREE.BoxGeometry(PIANO_W+20, 15, WD+20),
    new THREE.MeshStandardMaterial({color:0x050505, roughness: 0.8, metalness: 0.5})
);
base.position.set(0,-WH/2 - 7.5, 0); 
base.receiveShadow=true;
pianoGroup.add(base);

// Key Materials (Dark metallic look)
const MAT = {
    wh: new THREE.MeshStandardMaterial({color:0x222228, roughness:0.2, metalness: 0.8}),
    bl: new THREE.MeshStandardMaterial({color:0x000000, roughness:0.3, metalness: 0.9})
};

function makeTextSprite(msg, isBlack) {
    const c=document.createElement('canvas'); c.width=64; c.height=64;
    const x=c.getContext('2d');
    x.font='bold 26px monospace'; 
    x.fillStyle = isBlack ? '#ff00ff' : '#00ffff'; // Neon text
    x.textAlign='center'; x.textBaseline='middle'; x.fillText(msg,32,32);
    const s=new THREE.Sprite(new THREE.SpriteMaterial({map:new THREE.CanvasTexture(c),transparent:true}));
    s.scale.set(12,12,1); return s;
}

// Model 1: Data Crystals (Octahedrons)
function createCrystal(isBlack) {
    const g = new THREE.Group();
    const neonColor = isBlack ? 0xff00ff : 0x00ffff;
    
    // Wireframe glowing shell
    const glowMat = new THREE.MeshBasicMaterial({color: neonColor, wireframe: true, transparent: true, opacity: 0.3});
    const shell = new THREE.Mesh(new THREE.OctahedronGeometry(5, 0), glowMat);
    shell.position.y = 8;
    
    // Solid dark inner core
    const coreMat = new THREE.MeshStandardMaterial({color: 0x111111, metalness: 1.0, roughness: 0.1});
    const core = new THREE.Mesh(new THREE.OctahedronGeometry(3, 0), coreMat);
    core.position.y = 8;

    g.add(shell);
    g.add(core);
    
    g.userData.glowMat = glowMat;
    g.userData.neonColor = neonColor;
    g.userData.spinMesh = g; // We will spin the whole group
    return g;
}

// Model 2: Quantum Rings (Torus)
function createRing(isBlack) {
    const g = new THREE.Group();
    const neonColor = isBlack ? 0xff00ff : 0x00ffff;
    
    const glowMat = new THREE.MeshBasicMaterial({color: neonColor, wireframe: true, transparent: true, opacity: 0.3});
    const ring = new THREE.Mesh(new THREE.TorusGeometry(4, 1.5, 8, 16), glowMat);
    ring.rotation.x = Math.PI / 2;
    ring.position.y = 6;
    
    g.add(ring);
    
    g.userData.glowMat = glowMat;
    g.userData.neonColor = neonColor;
    g.userData.spinMesh = ring;
    return g;
}

const keyObjects=[], interactableMeshes=[];

for(let m=MIDI_MIN; m<=MIDI_MAX; m++) {
    const blk=isBlack(m), wi=whitesBefore(m), noteName=midiToName(m);
    let x = blk ? wi*WW - PIANO_W/2 + WW + ({1:-2,3:2,6:-3,8:0,10:3}[((m%12)+12)%12]||0) : wi*WW - PIANO_W/2 + WW/2;

    const mat = blk ? MAT.bl.clone() : MAT.wh.clone();
    const geo = blk ? new THREE.BoxGeometry(BW,BH,BD) : new THREE.BoxGeometry(WW-1.5,WH,WD);
    const restY = blk ? WH/2+BH/2 : WH/2;
    const zOff  = blk ? -(WD/2-BD/2) : 0;

    const keyGroup=new THREE.Group();
    keyGroup.position.set(x, restY, zOff);

    const mesh=new THREE.Mesh(geo,mat);
    mesh.castShadow=true; mesh.receiveShadow=true;
    keyGroup.add(mesh);

    // Load both Synthwave models
    const crystalObj = createCrystal(blk);
    crystalObj.position.set(0, blk?BH/2+2:WH/2+2, -(blk?BD/2:WD/2)+15);
    keyGroup.add(crystalObj);

    const ringObj = createRing(blk);
    ringObj.position.set(0, blk?BH/2+2:WH/2+2, -(blk?BD/2:WD/2)+15);
    ringObj.visible = false; 
    keyGroup.add(ringObj);

    const lbl = makeTextSprite(noteName, blk);
    lbl.position.set(0, blk?BH/2+4:WH/2+4, (blk?BD/2:WD/2)-12);
    lbl.visible = false;
    keyGroup.add(lbl);

    pianoGroup.add(keyGroup);
    mesh.userData = {isKey:true, index:keyObjects.length, name:noteName};
    interactableMeshes.push(mesh);
    keyObjects.push({
        midi:m, name:noteName, group:keyGroup, keyMesh:mesh,
        crystal: crystalObj, ring: ringObj, activeModel: crystalObj,
        label:lbl, glowMat: crystalObj.userData.glowMat, neonColor: crystalObj.userData.neonColor,
        restY: restY, pressed:false, glowIntensity:0
    });
}

function onResize() {
    if (window.innerHeight === 0) return;
    renderer.setSize(window.innerWidth, window.innerHeight);
    cam.aspect = window.innerWidth / window.innerHeight;
    let baseFov = 45; 
    let targetFov = (360 / Math.PI) * Math.atan( Math.tan((baseFov * Math.PI / 180) / 2) / cam.aspect );
    cam.fov = Math.min(targetFov, 120);
    cam.updateProjectionMatrix();
}
window.addEventListener('resize',onResize); onResize();

// --- RAYCASTING ---
const raycaster=new THREE.Raycaster(), mouse=new THREE.Vector2();
let activeKeyIdx = -1, cameraLocked = false;

function getIntersectedKey(e) {
    mouse.x=(e.clientX/window.innerWidth)*2-1;
    mouse.y=-(e.clientY/window.innerHeight)*2+1;
    raycaster.setFromCamera(mouse,cam);
    const hits=raycaster.intersectObjects(interactableMeshes);
    return hits.length>0 ? hits[0].object.userData.index : -1;
}

// --- MOUSE LOGIC & UI ---
window.addEventListener('pointerdown', (e) => {
    if (!cameraLocked) return; 
    if (e.button === 0 || e.button === 2) {
        let idx = getIntersectedKey(e);
        if (idx !== -1) {
            activeKeyIdx = idx;
            keyObjects[idx].pressed = true;
            console.log("WEB_NOTE_ON:" + keyObjects[idx].name);
        }
    }
});

window.addEventListener('pointerup', (e) => {
    if(activeKeyIdx !== -1) {
        keyObjects[activeKeyIdx].pressed = false;
        console.log("WEB_NOTE_OFF:" + keyObjects[activeKeyIdx].name);
        activeKeyIdx = -1;
    }
});
window.addEventListener('contextmenu', e => e.preventDefault()); 

document.getElementById('btnLock').addEventListener('click', e => {
    cameraLocked = !cameraLocked;
    controls.enabled = !cameraLocked; 
    e.target.textContent = cameraLocked ? "Camera: LOCKED (Playing)" : "Camera: UNLOCKED";
    e.target.style.background = cameraLocked ? "#00ffff" : "rgba(0, 20, 40, 0.8)";
    e.target.style.color = cameraLocked ? "#000" : "#00ffff";
    document.getElementById('hint').textContent = cameraLocked ? "System Locked. Tap keys to inject data." : "Sys Admin: Left-Drag=Pan | Right-Drag=Rotate | Scroll=Zoom";
});

let currentModel = 'crystal';
document.getElementById('btnModel').addEventListener('click', e => {
    currentModel = (currentModel === 'crystal') ? 'ring' : 'crystal';
    e.target.textContent = "Model: " + (currentModel === 'crystal' ? "Data Crystals" : "Quantum Rings");
    
    keyObjects.forEach(k => {
        k.crystal.visible = (currentModel === 'crystal');
        k.ring.visible = (currentModel === 'ring');
        k.activeModel = (currentModel === 'crystal') ? k.crystal : k.ring;
        k.glowMat = k.activeModel.userData.glowMat;
        k.neonColor = k.activeModel.userData.neonColor;
    });
});

document.getElementById('chkLabels').addEventListener('change', e => {
    keyObjects.forEach(k => k.label.visible = e.target.checked);
});

// ── Incoming from QML ──
window.externalNote = function(noteName, isPressed) {
    const k = keyObjects.find(ko => ko.name === noteName);
    if(k) k.pressed = isPressed;
};

// --- RENDER LOOP ---
const clock=new THREE.Clock();
function animate() {
    requestAnimationFrame(animate);
    const dt=clock.getDelta();
    controls.update();
    
    // Animate the Cyber Grid slowly moving backwards
    gridHelper.position.z = (gridHelper.position.z + 10 * dt) % 100;
    
    for(let i=0;i<keyObjects.length;i++) {
        const k=keyObjects[i];
        
        // Key physical movement
        const targetY=k.restY+(k.pressed?-6:0);
        k.group.position.y+=(targetY-k.group.position.y)*15*dt;
        
        // Spin the active model (Crystals or Rings)
        const spinSpeed = k.pressed ? 10.0 : 0.5;
        k.activeModel.userData.spinMesh.rotation.y += spinSpeed * dt;
        k.activeModel.userData.spinMesh.rotation.x += (spinSpeed * 0.5) * dt;
        
        // Glow Logic
        const tg=k.pressed?1.0:0.0;
        k.glowIntensity+=(tg-k.glowIntensity)*20*dt;
        
        if(k.glowIntensity>0.05) {
            // When pressed, wireframe becomes solid and intensely bright
            k.glowMat.opacity = 0.3 + (k.glowIntensity * 0.7);
            k.keyMesh.material.emissive.setHex(k.neonColor);
            k.keyMesh.material.emissiveIntensity = k.glowIntensity * 0.8;
        } else {
            k.glowMat.opacity = 0.3;
            k.keyMesh.material.emissive.setHex(0x000000);
        }
    }
    renderer.render(scene,cam);
}
animate();
</script>
</body></html>`
}