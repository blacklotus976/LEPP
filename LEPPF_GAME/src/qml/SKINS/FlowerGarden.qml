import QtQuick 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

PianoSkinInterface {
    id: skinRoot
    pluginName: "3D Flower Mania"
    category: "3D Environments"

    property bool pageReady: false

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
        backgroundColor: "#87CEEB"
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
    html, body { width:100%; height:100%; overflow:hidden; background: linear-gradient(to bottom, #1e90ff 0%, #87CEEB 40%, #e0f6ff 100%); font-family:sans-serif; }
    
    #threeCanvas { position:fixed; top:0; left:0; width:100%; height:100%; z-index:1; outline: none; }
    
    #overlay { position:absolute; top:15px; left:20px; color:#fff; font-size:13px; z-index:100; text-shadow: 1px 1px 3px rgba(0,0,0,0.8); }
    .btn { background:#ff4081; color:#fff; border:2px solid #fff; padding:6px 12px; cursor:pointer; border-radius:8px; font-weight:bold; transition: 0.2s; box-shadow: 0 4px 6px rgba(0,0,0,0.3); margin-bottom: 5px; }
    .btn:hover { background:#ff79b0; transform: translateY(-2px); }
    label { background:rgba(0,0,0,0.5); color:#fff; padding:6px 10px; border-radius:6px; cursor:pointer; margin-left:5px; }
</style>
</head><body>

<canvas id='threeCanvas'></canvas>

<div id="overlay">
    <button id="btnLock" class="btn">Camera: UNLOCKED</button>
    <label><input type="checkbox" id="chkLabels"> Show Notes</label>
    <br><span id="hint" style="color:#222; font-weight:bold; display:inline-block; margin-top:8px; text-shadow: 1px 1px 2px #fff;">Drag to explore the meadow. Lock to play keys with mouse.</span>
</div>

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
scene.fog = new THREE.FogExp2(0xe0f6ff, 0.0004); // Soft atmospheric haze

const cam = new THREE.PerspectiveCamera(45, window.innerWidth/window.innerHeight, 1, 6000);
cam.position.set(0, 500, 700);

const controls = new THREE.OrbitControls(cam, renderer.domElement);
controls.enableDamping = true; controls.dampingFactor = 0.08; 
controls.maxPolarAngle = Math.PI / 2.05; controls.enablePan = true; 
controls.mouseButtons = { LEFT: THREE.MOUSE.PAN, MIDDLE: THREE.MOUSE.DOLLY, RIGHT: THREE.MOUSE.ROTATE };

// --- WARM SUNLIGHT ---
scene.add(new THREE.AmbientLight(0xfff5e6, 0.9)); 
const sun = new THREE.DirectionalLight(0xffffff, 1.3);
sun.position.set(-500, 1000, 400);
sun.castShadow = true;
sun.shadow.mapSize.set(2048, 2048);
sun.shadow.camera.left = -1000; sun.shadow.camera.right = 1000;
sun.shadow.camera.top = 1000; sun.shadow.camera.bottom = -1000;
scene.add(sun);

const bounce = new THREE.DirectionalLight(0xaaccff, 0.5); 
bounce.position.set(300, -200, -300);
scene.add(bounce);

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

pianoGroup.position.set(0, -100, -200);
pianoGroup.rotation.x = -0.15;

// The base meadow floor
const meadowGeo = new THREE.CylinderGeometry(2500, 2500, 20, 64);
const meadowMat = new THREE.MeshLambertMaterial({color:0x3b8e3d}); // Rich grass green
const meadow = new THREE.Mesh(meadowGeo, meadowMat);
meadow.position.set(0, -WH - 10, 0);
meadow.receiveShadow = true;
pianoGroup.add(meadow);

const MAT = {
    wh: new THREE.MeshStandardMaterial({color:0xfffdf0, roughness:0.2}),
    bl: new THREE.MeshStandardMaterial({color:0x111111, roughness:0.4})  
};

// ==========================================
// 🌸 EXTREME PROCEDURAL FLOWER GENERATORS 🌸
// ==========================================

function createPoppy() { // Complex Poppy (Παπαρούνα)
    const g = new THREE.Group();
    const petalMat = new THREE.MeshLambertMaterial({color: 0xff0800, side: THREE.DoubleSide});
    const centerMat = new THREE.MeshLambertMaterial({color: 0x0a0a0a});
    const geo = new THREE.SphereGeometry(4, 16, 16);
    
    // 2 Layers of petals
    for(let j=0; j<2; j++) {
        for(let i=0; i<5; i++) {
            const p = new THREE.Mesh(geo, petalMat);
            p.scale.set(1.2, 0.1, 1.4);
            p.rotation.y = ((Math.PI * 2) / 5) * i + (j * 0.5);
            p.position.x = Math.cos(p.rotation.y) * (1.5 + j);
            p.position.z = Math.sin(p.rotation.y) * (1.5 + j);
            p.rotation.x = 0.2 + (j*0.2); // Inner layer stands up more
            g.add(p);
        }
    }
    const c = new THREE.Mesh(new THREE.CylinderGeometry(1.5, 1.8, 1, 16), centerMat);
    c.position.y = 0.5;
    g.add(c);
    return g;
}

function createRose() { // High-Density Rose
    const g = new THREE.Group();
    const mat = new THREE.MeshLambertMaterial({color: 0xff0055, side: THREE.DoubleSide});
    const geo = new THREE.SphereGeometry(3.5, 12, 12);
    
    // 20 overlapping petals
    for(let i=0; i<20; i++) {
        const p = new THREE.Mesh(geo, mat);
        p.scale.set(1, 1.3, 0.2);
        const angle = i * 0.8; 
        const radius = 0.2 + (i * 0.15); // Spiral outwards
        p.position.set(Math.cos(angle)*radius, i*0.08, Math.sin(angle)*radius);
        p.rotation.y = -angle;
        p.rotation.x = 0.1 + (i*0.04); // Outer petals lean out
        g.add(p);
    }
    return g;
}

function createCyclamen() { // Complex Cyclamen
    const g = new THREE.Group();
    const mat = new THREE.MeshLambertMaterial({color: 0xee44ee, side: THREE.DoubleSide});
    const geo = new THREE.ConeGeometry(2, 8, 16);
    
    for(let i=0; i<6; i++) {
        const p = new THREE.Mesh(geo, mat);
        const angle = (Math.PI * 2 / 6) * i;
        p.position.set(Math.cos(angle)*1.2, 3, Math.sin(angle)*1.2);
        p.rotation.x = Math.PI - 0.5; // Swept aggressively back
        p.rotation.y = -angle;
        g.add(p);
    }
    return g;
}

function createDaisy() { // High-Detail Daisy
    const g = new THREE.Group();
    const petalMat = new THREE.MeshLambertMaterial({color: 0xffffff});
    const centerMat = new THREE.MeshLambertMaterial({color: 0xffcc00});
    const geo = new THREE.BoxGeometry(1.2, 0.2, 7);
    
    // 16 Petals
    for(let i=0; i<16; i++) {
        const p = new THREE.Mesh(geo, petalMat);
        p.rotation.y = (Math.PI * 2 / 16) * i;
        g.add(p);
    }
    const c = new THREE.Mesh(new THREE.SphereGeometry(2.2, 16, 16), centerMat);
    c.scale.set(1, 0.4, 1);
    c.position.y = 0.3;
    g.add(c);
    return g;
}

function createLotus() { // Majestic Lotus
    const g = new THREE.Group();
    const petalMat = new THREE.MeshLambertMaterial({color: 0xffaadd, side: THREE.DoubleSide});
    const geo = new THREE.ConeGeometry(2, 9, 4); // Pointy petals
    
    // 3 layers of lotus petals
    let petalCount = 0;
    for(let layer=0; layer<3; layer++) {
        let count = 6 + (layer * 3);
        for(let i=0; i<count; i++) {
            const p = new THREE.Mesh(geo, petalMat);
            const angle = (Math.PI * 2 / count) * i + (layer * 0.2);
            const radius = 1 + (layer * 1.5);
            p.position.set(Math.cos(angle)*radius, -layer*0.5 + 2, Math.sin(angle)*radius);
            p.rotation.x = 0.4 + (layer * 0.3); // Open outwards
            p.rotation.y = -angle - Math.PI/2;
            g.add(p);
            petalCount++;
        }
    }
    const centerMat = new THREE.MeshLambertMaterial({color: 0xffee00});
    const c = new THREE.Mesh(new THREE.CylinderGeometry(1.5, 1, 1, 16), centerMat);
    c.position.y = 1;
    g.add(c);
    return g;
}

const flowerGenerators = [createPoppy, createRose, createCyclamen, createDaisy, createLotus];

function buildFlower(idx, asBackground = false) {
    const g = new THREE.Group();
    const stem = new THREE.Mesh(new THREE.CylinderGeometry(0.5, 0.5, 16), new THREE.MeshLambertMaterial({color: 0x228b22}));
    stem.position.y = 8;
    g.add(stem);

    let head = flowerGenerators[idx % flowerGenerators.length]();
    head.position.y = 16;
    g.add(head);
    
    if(!asBackground) {
        g.scale.set(0.3, 0.3, 0.3); // Keys start as buds
    }
    return g;
}

function makeTextSprite(msg) {
    const c=document.createElement('canvas'); c.width=64; c.height=64;
    const x=c.getContext('2d');
    x.font='bold 28px monospace'; x.fillStyle='#000';
    x.textAlign='center'; x.textBaseline='middle'; x.fillText(msg,32,32);
    const s=new THREE.Sprite(new THREE.SpriteMaterial({map:new THREE.CanvasTexture(c),transparent:true}));
    s.scale.set(12,12,1); return s;
}

// --- PLANT THE PIANO KEYS ---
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

    const flower = buildFlower(m, false);
    flower.position.set(0, blk?BH/2:WH/2, -(blk?BD/2:WD/2)+15);
    keyGroup.add(flower);

    const lbl = makeTextSprite(noteName);
    lbl.position.set(0, blk?BH/2+2:WH/2+2, (blk?BD/2:WD/2)-10);
    lbl.visible = false;
    keyGroup.add(lbl);

    pianoGroup.add(keyGroup);
    mesh.userData = {isKey:true, index:keyObjects.length, name:noteName};
    interactableMeshes.push(mesh);
    keyObjects.push({
        midi:m, name:noteName, group:keyGroup, keyMesh:mesh,
        flower: flower, label:lbl, restY: restY, pressed:false, black:blk
    });
}

// --- PLANT THE MANIACAL BACKGROUND MEADOW ---
// We generate 600 complex flowers surrounding the piano!
const bgGroup = new THREE.Group();
for(let i=0; i<600; i++) {
    const fIdx = Math.floor(Math.random() * flowerGenerators.length);
    const bgFlower = buildFlower(fIdx, true);
    
    // Random placement within a 3000px radius
    const angle = Math.random() * Math.PI * 2;
    const radius = 300 + (Math.random() * 1500); // Keep them away from dead center (the piano)
    
    bgFlower.position.set(Math.cos(angle) * radius, -10, Math.sin(angle) * radius);
    bgFlower.rotation.y = Math.random() * Math.PI * 2;
    bgFlower.rotation.z = (Math.random() - 0.5) * 0.2; // slight wind tilt
    
    // Massive size variations
    const s = 1.0 + (Math.random() * 2.5);
    bgFlower.scale.set(s, s, s);
    
    bgGroup.add(bgFlower);
}
pianoGroup.add(bgGroup);

// --- FLOATING POLLEN PARTICLES ---
const particlesGeo = new THREE.BufferGeometry();
const particleCount = 1500;
const posArray = new Float32Array(particleCount * 3);
for(let i=0; i<particleCount*3; i++) {
    posArray[i] = (Math.random() - 0.5) * 3000;
}
particlesGeo.setAttribute('position', new THREE.BufferAttribute(posArray, 3));
const particleMat = new THREE.PointsMaterial({
    size: 4, color: 0xffffcc, transparent: true, opacity: 0.8,
    blending: THREE.AdditiveBlending
});
const particleSystem = new THREE.Points(particlesGeo, particleMat);
particleSystem.position.y = 200;
scene.add(particleSystem);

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

// --- MOUSE LOGIC & UI ---
const raycaster=new THREE.Raycaster(), mouse=new THREE.Vector2();
let activeKeyIdx = -1, cameraLocked = false;

function getIntersectedKey(e) {
    mouse.x=(e.clientX/window.innerWidth)*2-1;
    mouse.y=-(e.clientY/window.innerHeight)*2+1;
    raycaster.setFromCamera(mouse,cam);
    const hits=raycaster.intersectObjects(interactableMeshes);
    return hits.length>0 ? hits[0].object.userData.index : -1;
}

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
    e.target.style.background = cameraLocked ? "#4CAF50" : "#ff4081";
    document.getElementById('hint').textContent = cameraLocked ? "Locked. Click keys to play." : "Drag to explore the meadow. Lock to play keys with mouse.";
});

document.getElementById('chkLabels').addEventListener('change', e => {
    if (keyObjects && keyObjects.length > 0) {
        keyObjects.forEach(k => { if(k.label) k.label.visible = e.target.checked; });
    }
});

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
    
    // Animate Pollen
    particleSystem.rotation.y += 0.05 * dt;
    const positions = particleSystem.geometry.attributes.position.array;
    for(let i=1; i<particleCount*3; i+=3) {
        positions[i] -= 20 * dt; // slowly fall
        if(positions[i] < -500) positions[i] = 1000;
    }
    particleSystem.geometry.attributes.position.needsUpdate = true;
    
    for(let i=0;i<keyObjects.length;i++) {
        const k=keyObjects[i];
        
        const targetY = k.restY + (k.pressed ? -6 : 0);
        k.group.position.y += (targetY - k.group.position.y) * 15 * dt;
        
        // Blooming logic
        const targetScale = k.pressed ? 1.6 : 0.3; // Much larger bloom!
        k.flower.scale.x += (targetScale - k.flower.scale.x) * 12 * dt;
        k.flower.scale.y += (targetScale - k.flower.scale.y) * 12 * dt;
        k.flower.scale.z += (targetScale - k.flower.scale.z) * 12 * dt;
        
        if (k.pressed) {
            k.flower.rotation.y += 4.0 * dt; // Spin wildly when played
        }
    }
    renderer.render(scene,cam);
}
animate();
</script>
</body></html>`
}