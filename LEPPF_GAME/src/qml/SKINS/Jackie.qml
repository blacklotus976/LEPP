import QtQuick 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

PianoSkinInterface {
    id: skinRoot
    pluginName: "3D Spooky Pumpkins"
    category: "3D Environments"

    property bool pageReady: false

    // 1. INCOMING: QML tells the 3D Skin to press a key
    function onNoteEvent(note, isPressed) {
        if (pageReady) {
            view.runJavaScript(`externalNote('${note}', ${isPressed})`);
        }
    }

    Component.onCompleted: {
        view.loadHtml(htmlContent, "about:blank");
    }

    onShowSettingsChanged: {
        if (pageReady) {
            let action = showSettings ? "block" : "none";
            let script = "document.getElementById('overlay').style.display = '" + action + "';";
            // If we hide settings, force it into "Locked/Playing" mode instantly
            if (!showSettings) {
                script += "if (typeof cameraLocked !== 'undefined' && !cameraLocked) { document.getElementById('btnLock').click(); }";
            }
            view.runJavaScript(script);
        }
    }

    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "#05020a"
        settings.showScrollBars: false

        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus) {
                skinRoot.pageReady = true;

                // INSTANT BOOT FIX: Apply the UI visibility and click the lock button if needed right as the page loads!
                let script = "document.getElementById('overlay').style.display = '" + (skinRoot.showSettings ? "block" : "none") + "';";
                if (!skinRoot.showSettings) {
                    script += "if (typeof cameraLocked !== 'undefined' && !cameraLocked) { document.getElementById('btnLock').click(); }";
                }
                view.runJavaScript(script);
            }
        }
    }

    // 2. OUTGOING: 3D Skin tells QML a key was clicked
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
                // --- THE DEBUGGER: Print all actual JS errors to Qt Console! ---
                console.log("[WebEngine JS Line " + lineNumber + "]:", msgStr);
            }
        }
    }

    property string htmlContent: `<!DOCTYPE html><html><head><meta charset='utf-8'>
<style>
    * { margin:0; padding:0; box-sizing:border-box; }
    html, body { width:100%; height:100%; overflow:hidden; background: radial-gradient(circle at center, #1a0b2e 0%, #000000 100%); }
    canvas { display: block; outline: none; }
    #overlay { position:absolute; top:15px; left:20px; color:#ffaa00; font-family:monospace; font-size:13px; z-index:100; }
    .btn { background:#222; color:#0fa; border:1px solid #0fa; padding:4px 8px; cursor:pointer; border-radius:4px; font-family:monospace; }
    .btn:hover { background:#0fa; color:#000; }
    select, label { background:#222; color:#fff; padding:4px; font-family:monospace; border:1px solid #555; border-radius:4px; cursor:pointer; margin-left:5px; }
</style>
</head><body>

<div id="overlay">
    <button id="btnLock" class="btn">Camera: UNLOCKED</button>
    <button id="btnModel" class="btn">Model: Pumpkins</button>
    <label><input type="checkbox" id="chkLabels"> Note Names</label>
    <br><span id="hint" style="color:#aaa; display:inline-block; margin-top:8px;">Unlocked: Left-Drag=Pan | Right-Drag=Rotate | Scroll=Zoom</span>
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
// FOG REMOVED: The scene will now be crystal clear no matter how far you zoom out!

const cam = new THREE.PerspectiveCamera(45, window.innerWidth/window.innerHeight, 1, 5000);
cam.position.set(0, 450, 600);

const controls = new THREE.OrbitControls(cam, renderer.domElement);
controls.enableDamping = true;
controls.dampingFactor = 0.1; 
controls.maxPolarAngle = Math.PI / 2.1;
controls.enablePan = true; 
// FIX: Left Click = Drag/Pan, Right Click = Rotate, Scroll = Zoom
controls.mouseButtons = { LEFT: THREE.MOUSE.PAN, MIDDLE: THREE.MOUSE.DOLLY, RIGHT: THREE.MOUSE.ROTATE };


// --- LIGHTING ---
scene.add(new THREE.AmbientLight(0x221133, 1.0));
const moonLight = new THREE.DirectionalLight(0x88bbff, 0.6);
moonLight.position.set(-300, 500, -200);
moonLight.castShadow = true;
moonLight.shadow.mapSize.set(2048, 2048);
scene.add(moonLight);
const warmFill = new THREE.DirectionalLight(0xff5500, 0.3);
warmFill.position.set(300, 100, 200);
scene.add(warmFill);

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

const base = new THREE.Mesh(
    new THREE.BoxGeometry(PIANO_W+40, 20, WD+40),
    new THREE.MeshPhongMaterial({color:0x110515})
);
base.position.set(0,-WH,0); base.receiveShadow=true;
pianoGroup.add(base);

const MAT = {
    wh: new THREE.MeshStandardMaterial({color:0xeeeeee, roughness:0.2}),
    bl: new THREE.MeshStandardMaterial({color:0x111111, roughness:0.4})
};

function makeTextSprite(msg) {
    const c=document.createElement('canvas'); c.width=64; c.height=64;
    const x=c.getContext('2d');
    x.font='bold 28px monospace'; x.fillStyle='rgba(255,255,255,0.7)';
    x.textAlign='center'; x.textBaseline='middle'; x.fillText(msg,32,32);
    const s=new THREE.Sprite(new THREE.SpriteMaterial({map:new THREE.CanvasTexture(c),transparent:true}));
    s.scale.set(12,12,1); return s;
}

function createPumpkin() {
    const g=new THREE.Group();
    const glowMat=new THREE.MeshStandardMaterial({color:0x000000,emissive:0x000000,emissiveIntensity:2.0});
    const body=new THREE.Mesh(new THREE.SphereGeometry(8,16,16), new THREE.MeshStandardMaterial({color:0xcc5500,roughness:0.6}));
    body.scale.set(1.2,0.8,1.2); g.add(body);
    const stem=new THREE.Mesh(new THREE.CylinderGeometry(0.8,1.2,4), new THREE.MeshStandardMaterial({color:0x228822}));
    stem.position.set(0,7,0); g.add(stem);
    const eyeL=new THREE.Mesh(new THREE.ConeGeometry(2.5,3.5,3),glowMat); eyeL.rotation.x=Math.PI/2; eyeL.position.set(-3.5,2,8.5); g.add(eyeL);
    const eyeR=new THREE.Mesh(new THREE.ConeGeometry(2.5,3.5,3),glowMat); eyeR.rotation.x=Math.PI/2; eyeR.position.set(3.5,2,8.5); g.add(eyeR);
    const mouth=new THREE.Mesh(new THREE.BoxGeometry(7,1.5,2),glowMat); mouth.position.set(0,-2,8.5); g.add(mouth);
    g.userData.glowMat=glowMat; g.rotation.y=(Math.random()-0.5)*0.4; return g;
}

function createDuck() {
    const g = new THREE.Group();
    const bm = new THREE.MeshStandardMaterial({color:0xffcc00,roughness:0.5});
    const gm = new THREE.MeshStandardMaterial({color:0xff5500,emissive:0x000000});
    
    // FIX: Safely set scale using Three.js methods
    const body = new THREE.Mesh(new THREE.SphereGeometry(6,16,16), bm);
    body.scale.set(1.2, 1, 1.5);
    g.add(body);
    
    const h = new THREE.Mesh(new THREE.SphereGeometry(4,16,16), bm); 
    h.position.set(0,6,4); 
    g.add(h);
    
    const b = new THREE.Mesh(new THREE.ConeGeometry(2,5,4), gm); 
    b.rotation.x = Math.PI/2; 
    b.position.set(0,6,8); 
    g.add(b);
    
    g.userData.glowMat = gm; 
    g.rotation.y = (Math.random()-0.5)*0.3; 
    return g;
}

const keyObjects=[], interactableMeshes=[];

for(let m=MIDI_MIN; m<=MIDI_MAX; m++) {
    const blk=isBlack(m), wi=whitesBefore(m), noteName=midiToName(m);
    let x = blk ? wi*WW - PIANO_W/2 + WW + ({1:-2,3:2,6:-3,8:0,10:3}[((m%12)+12)%12]||0) : wi*WW - PIANO_W/2 + WW/2;

    const mat = blk ? MAT.bl.clone() : MAT.wh.clone();
    const geo = blk ? new THREE.BoxGeometry(BW,BH,BD) : new THREE.BoxGeometry(WW-1.5,WH,WD);
    const restY = blk ? WH+BH/2 : WH/2;
    const zOff  = blk ? -(WD/2-BD/2) : 0;

    const keyGroup=new THREE.Group();
    keyGroup.position.set(x, restY, zOff);

    const mesh=new THREE.Mesh(geo,mat);
    mesh.castShadow=true; mesh.receiveShadow=true;
    keyGroup.add(mesh);

    // Pre-load both models so we can toggle them instantly
    const pumpkinObj = createPumpkin();
    pumpkinObj.position.set(0, blk?BH/2+5:WH/2+5, -(blk?BD/2:WD/2)+12);
    keyGroup.add(pumpkinObj);

    const duckObj = createDuck();
    duckObj.position.set(0, blk?BH/2+5:WH/2+5, -(blk?BD/2:WD/2)+12);
    duckObj.visible = false; // Hidden by default
    keyGroup.add(duckObj);

    const lbl = makeTextSprite(noteName);
    lbl.position.set(0, blk?BH/2+2:WH/2+2, (blk?BD/2:WD/2)-10);
    lbl.visible = false;
    keyGroup.add(lbl);

    pianoGroup.add(keyGroup);
    mesh.userData = {isKey:true, index:keyObjects.length, name:noteName};
    interactableMeshes.push(mesh);
    keyObjects.push({
        midi:m, name:noteName, group:keyGroup, keyMesh:mesh,
        pumpkin: pumpkinObj, duck: duckObj, activeModel: pumpkinObj, // Store refs
        label:lbl, glowMat: pumpkinObj.userData.glowMat,
        restY: restY, pressed:false, glowIntensity:0
    });
}

function onResize() {
    if (window.innerHeight === 0) return; // Prevent divide-by-zero crash on startup
    
    renderer.setSize(window.innerWidth, window.innerHeight);
    cam.aspect = window.innerWidth / window.innerHeight;
    
    // Mathematically lock the horizontal FOV, but cap it so it never crashes!
    let baseFov = 45; 
    let targetFov = (360 / Math.PI) * Math.atan( Math.tan((baseFov * Math.PI / 180) / 2) / cam.aspect );
    
    cam.fov = Math.min(targetFov, 120); // Cap at 120 so Three.js never panics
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
    // If unlocked, do nothing here. Let OrbitControls move/rotate the camera!
    if (!cameraLocked) return; 
    
    // If locked, left and right click will play notes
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

// Prevent the native right-click menu from popping up when dragging/playing
window.addEventListener('contextmenu', e => e.preventDefault()); 

// Lock Button Logic
document.getElementById('btnLock').addEventListener('click', e => {
    cameraLocked = !cameraLocked;
    controls.enabled = !cameraLocked; // Disable OrbitControls when locked to play piano!
    e.target.textContent = cameraLocked ? "Camera: LOCKED (Playing)" : "Camera: UNLOCKED";
    e.target.style.background = cameraLocked ? "#0fa" : "#222";
    e.target.style.color = cameraLocked ? "#000" : "#0fa";
    document.getElementById('hint').textContent = cameraLocked ? "Play keys with Left/Right click!" : "Unlocked: Left-Drag=Pan | Right-Drag=Rotate | Scroll=Zoom";
});

// Cycle Model Button
let currentModel = 'pumpkin';
document.getElementById('btnModel').addEventListener('click', e => {
    currentModel = (currentModel === 'pumpkin') ? 'duck' : 'pumpkin';
    e.target.textContent = "Model: " + (currentModel === 'pumpkin' ? "Pumpkins" : "Ducks");
    
    keyObjects.forEach(k => {
        k.pumpkin.visible = (currentModel === 'pumpkin');
        k.duck.visible = (currentModel === 'duck');
        k.activeModel = (currentModel === 'pumpkin') ? k.pumpkin : k.duck;
        k.glowMat = k.activeModel.userData.glowMat;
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



// ── Incoming from QML ──
// window.externalNote = function(noteName, isPressed) {
//     const k=keyObjects.find(ko=>ko.name===noteName);
//     if(k) k.pressed=isPressed;
// };

// --- RENDER LOOP ---
const clock=new THREE.Clock();
function animate() {
    requestAnimationFrame(animate);
    const dt=clock.getDelta();
    controls.update();
    for(let i=0;i<keyObjects.length;i++) {
        const k=keyObjects[i];
        const targetY=k.restY+(k.pressed?-6:0);
        k.group.position.y+=(targetY-k.group.position.y)*15*dt;
        const tg=k.pressed?1.0:0.0;
        k.glowIntensity+=(tg-k.glowIntensity)*20*dt;
        if(k.glowIntensity>0.01) {
            k.glowMat.emissive.setHex(0xffaa00);
            k.glowMat.emissiveIntensity=k.glowIntensity*3.0;
            k.keyMesh.material.emissive.setHex(0x221100);
        } else {
            k.glowMat.emissive.setHex(0x000000);
            k.keyMesh.material.emissive.setHex(0x000000);
        }
    }
    renderer.render(scene,cam);
}
animate();
</script>
</body></html>`
}