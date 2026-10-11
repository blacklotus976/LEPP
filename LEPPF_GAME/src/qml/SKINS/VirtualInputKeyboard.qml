import QtQuick 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

PianoSkinInterface {
    id: skinRoot
    pluginName: "AR Pumpkin Vision"
    category: "3D Environments"

    property bool pageReady: false

    // 1. INCOMING: QML tells the 3D Skin to press a key
    function onNoteEvent(note, isPressed) {
        if (pageReady) {
            view.runJavaScript(`externalNote('${note}', ${isPressed})`);
        }
    }

    Component.onCompleted: {
        // We MUST pretend we are on localhost, otherwise Chromium's security
        // engine completely hides the webcam (navigator.mediaDevices) API!
        view.loadHtml(htmlContent, "https://localhost/");
    }

    onShowSettingsChanged: {
        if (pageReady) {
            let action = showSettings ? "block" : "none";
            let script = "document.getElementById('overlay').style.display = '" + action + "';";
            if (!showSettings) {
                script += "if (typeof mode !== 'undefined' && mode !== 'PLAY') { setMode('PLAY'); }";
            }
            view.runJavaScript(script);
        }
    }

    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "transparent"
        settings.showScrollBars: false

        // REQUIRED FOR WEBCAM:
        onFeaturePermissionRequested: function(url, feature) {
            grantFeaturePermission(url, feature, true);
        }

        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus) {
                skinRoot.pageReady = true;
                let script = "document.getElementById('overlay').style.display = '" + (skinRoot.showSettings ? "block" : "none") + "';";
                if (!skinRoot.showSettings) {
                    script += "if (typeof mode !== 'undefined' && mode !== 'PLAY') { setMode('PLAY'); }";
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
            else if (level === WebEngineView.ErrorMessageLevel) {
                console.log("[WebEngine JS Error Line " + lineNumber + "]:", msgStr);
            }
        }
    }

    property string htmlContent: `<!DOCTYPE html><html><head><meta charset='utf-8'>
<style>
    * { margin:0; padding:0; box-sizing:border-box; }
    html, body { width:100%; height:100%; overflow:hidden; background: #000; font-family:monospace; }
    
    /* FIX: object-fit:fill ensures video coordinates perfectly match screen coordinates */
    #camVideo { position:fixed; top:0; left:0; width:100%; height:100%; object-fit:fill; transform:scaleX(-1); opacity:0.6; z-index:0; }
    #threeCanvas { position:fixed; top:0; left:0; width:100%; height:100%; z-index:1; outline: none; }
    #handCanvas { position:fixed; top:0; left:0; width:100%; height:100%; z-index:2; pointer-events:none; }
    
    #overlay { position:absolute; top:45px; left:20px; color:#ffaa00; font-size:13px; z-index:100; }
    .btn { background:#222; color:#0fa; border:1px solid #0fa; padding:4px 8px; cursor:pointer; border-radius:4px; font-family:monospace; }
    .btn:hover { background:#0fa; color:#000; }
    label { background:#222; color:#fff; padding:4px; border:1px solid #555; border-radius:4px; cursor:pointer; margin-left:5px; }

    #modeBanner {
        position:fixed; top:0; left:0; right:0; height:38px;
        display:flex; align-items:center; justify-content:center; gap:16px;
        font:bold 12px monospace; letter-spacing:2px; z-index:20;
        transition:background 0.3s,color 0.3s;
        background:rgba(0,0,0,0.85); border-bottom:1px solid #222;
    }
    #modeLabel { transition:color 0.3s; }
    #modeHint { font-size:9px; font-weight:normal; color:#aaa; letter-spacing:1px; }
    #camDot { width:7px; height:7px; border-radius:50%; background:#f00; flex-shrink:0; margin-right:-8px; }

    #noCamera {
        position:fixed; top:50%; left:50%; transform:translate(-50%,-50%);
        background:#060606; border:1px solid #222; border-radius:8px;
        padding:30px 40px; text-align:center; color:#444; line-height:2.2; z-index:30; display:none;
    }

    /* FULL DEBUG PANEL */
    #debugPanel {
        position:fixed; bottom:20px; left:20px; background:rgba(0,0,0,0.8);
        border:1px solid #0fa; color:#0fa; padding:10px; font-size:11px; z-index:100; border-radius:4px;
    }
</style>
</head><body>

<video id='camVideo' autoplay playsinline muted></video>
<canvas id='threeCanvas'></canvas>
<canvas id='handCanvas'></canvas>

<div id='modeBanner'>
  <div id='camDot'></div>
  <span id='modeLabel' style='color:#0fa'>● PLAY MODE</span>
  <span id='modeHint'>Both fists → Unlock & Move. Mouse: Click to play.</span>
</div>

<div id="overlay">
    <button id="btnLock" class="btn">Camera: LOCKED (Playing)</button>
    <button id="btnModel" class="btn">Model: Pumpkins</button>
    <label><input type="checkbox" id="chkLabels"> Note Names</label>
    <label><input type="checkbox" id="chkHands" checked> Show Skeleton & Debug Hitboxes</label>
</div>

<div id="debugPanel">
    <b>AI DEBUG STATUS</b><br>
    Hands Detected: <span id="dbgHands">0</span><br>
    Gestures: <span id="dbgGestures">None</span><br>
    Render FPS: <span id="dbgFps">0</span>
</div>

<div id='noCamera'><b>No Camera Found</b><br>This AR plugin requires a webcam.</div>

<script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'></script>
<script src='https://cdn.jsdelivr.net/npm/three@0.128.0/examples/js/controls/OrbitControls.js'></script>

<script>
// --- SCENE SETUP ---
const canvas = document.getElementById('threeCanvas');
const renderer = new THREE.WebGLRenderer({canvas: canvas, antialias: true, alpha: true}); 
renderer.setPixelRatio(window.devicePixelRatio);
renderer.shadowMap.enabled = true;

const scene = new THREE.Scene();
const cam = new THREE.PerspectiveCamera(45, window.innerWidth/window.innerHeight, 1, 5000);
cam.position.set(0, 450, 600);

const controls = new THREE.OrbitControls(cam, renderer.domElement);
controls.enableDamping = true;
controls.dampingFactor = 0.1; 
controls.maxPolarAngle = Math.PI / 2.1;
controls.enablePan = true; 
controls.mouseButtons = { LEFT: THREE.MOUSE.PAN, MIDDLE: THREE.MOUSE.DOLLY, RIGHT: THREE.MOUSE.ROTATE };
controls.enabled = false; // Start Locked (Play mode)

// --- LIGHTING ---
scene.add(new THREE.AmbientLight(0x221133, 1.0));
const moonLight = new THREE.DirectionalLight(0x88bbff, 0.6);
moonLight.position.set(-300, 500, -200);
moonLight.castShadow = true;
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

// FIX: Set a more natural AR starting position (down and tilted forward)
pianoGroup.position.set(0, -150, -250);
pianoGroup.rotation.x = -0.25;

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
    const body = new THREE.Mesh(new THREE.SphereGeometry(6,16,16), bm);
    body.scale.set(1.2, 1, 1.5); g.add(body);
    const h = new THREE.Mesh(new THREE.SphereGeometry(4,16,16), bm); h.position.set(0,6,4); g.add(h);
    const b = new THREE.Mesh(new THREE.ConeGeometry(2,5,4), gm); b.rotation.x = Math.PI/2; b.position.set(0,6,8); g.add(b);
    g.userData.glowMat = gm; g.rotation.y = (Math.random()-0.5)*0.3; return g;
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

    const pumpkinObj = createPumpkin();
    pumpkinObj.position.set(0, blk?BH/2+5:WH/2+5, -(blk?BD/2:WD/2)+12);
    keyGroup.add(pumpkinObj);

    const duckObj = createDuck();
    duckObj.position.set(0, blk?BH/2+5:WH/2+5, -(blk?BD/2:WD/2)+12);
    duckObj.visible = false; 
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
        pumpkin: pumpkinObj, duck: duckObj, activeModel: pumpkinObj,
        label:lbl, glowMat: pumpkinObj.userData.glowMat,
        restY: restY, pressed:false, glowIntensity:0, black:blk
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
    document.getElementById('handCanvas').width=window.innerWidth;
    document.getElementById('handCanvas').height=window.innerHeight;
}
window.addEventListener('resize',onResize); onResize();

// ═══════════════════════════════════════════════════════════
//  MODE STATE & MOUSE
// ═══════════════════════════════════════════════════════════
let mode = 'PLAY'; 
let bothFistActive = false;
let bothFistLatch = false;
let fistHoldStart=0;

const modeLabel=document.getElementById('modeLabel');
const modeHint=document.getElementById('modeHint');
const banner=document.getElementById('modeBanner');
const btnLock = document.getElementById('btnLock');

function setMode(m){
    mode=m;
    let locked = (m === 'PLAY');
    controls.enabled = !locked; // Orbit controls allowed if Unlocked
    
    if(m==='POSITION'){
        modeLabel.style.color='#fa0';
        modeLabel.textContent='⚙ POSITION MODE';
        modeHint.textContent='Hands: Right=Rotate · Left=Pan | Mouse: Right-Click=Rotate · Left-Click=Pan';
        banner.style.background='rgba(30,15,0,0.92)';
        btnLock.textContent = "Camera: UNLOCKED";
        btnLock.style.background = "#222";
        btnLock.style.color = "#0fa";
        releaseAllFingerKeys();
        for(let i=0;i<keyObjects.length;i++) if(keyObjects[i].pressed) releaseKeyM(i);
    } else {
        modeLabel.style.color='#0fa';
        modeLabel.textContent='● PLAY MODE';
        modeHint.textContent='Both fists → Unlock position | Mouse: Click to play';
        banner.style.background='rgba(0,0,0,0.85)';
        btnLock.textContent = "Camera: LOCKED (Playing)";
        btnLock.style.background = "#0fa";
        btnLock.style.color = "#000";
    }
}

function updateModeToggle(leftIsFist, rightIsFist){
    const bothFist = leftIsFist && rightIsFist;
    if(bothFist && !bothFistLatch){
        if(!bothFistActive){
            bothFistActive=true;
            fistHoldStart=performance.now();
        } else if(performance.now()-fistHoldStart > 600){
            bothFistLatch=true; 
            bothFistActive=false;
            setMode(mode==='PLAY'?'POSITION':'PLAY');
        }
    } else if(!bothFist){
        bothFistActive=false;
        if(bothFistLatch && !leftIsFist && !rightIsFist) bothFistLatch=false;
    }
}

// Mouse logic
const raycaster=new THREE.Raycaster(), mouse=new THREE.Vector2();
let activeMouseKeyIdx = -1;

function getIntersectedKey(e) {
    mouse.x=(e.clientX/window.innerWidth)*2-1;
    mouse.y=-(e.clientY/window.innerHeight)*2+1;
    raycaster.setFromCamera(mouse,cam);
    const hits=raycaster.intersectObjects(interactableMeshes);
    return hits.length>0 ? hits[0].object.userData.index : -1;
}

window.addEventListener('pointerdown', (e) => {
    if (mode !== 'PLAY') return; // OrbitControls handles the mouse if not playing
    if (e.button === 0 || e.button === 2) {
        let idx = getIntersectedKey(e);
        if (idx !== -1) {
            activeMouseKeyIdx = idx;
            pressKeyM(idx);
        }
    }
});
window.addEventListener('pointerup', (e) => {
    if(activeMouseKeyIdx !== -1) {
        releaseKeyM(activeMouseKeyIdx);
        activeMouseKeyIdx = -1;
    }
});
window.addEventListener('contextmenu', e => e.preventDefault()); 

btnLock.addEventListener('click', e => {
    setMode(mode === 'PLAY' ? 'POSITION' : 'PLAY');
});

// ═══════════════════════════════════════════════════════════
//  HAND TRACKING PLAY LOGIC
// ═══════════════════════════════════════════════════════════
const pressedKeys=new Set();

function pressKeyM(idx){
    if(pressedKeys.has(idx)) return;
    pressedKeys.add(idx);
    keyObjects[idx].pressed=true;
    console.log("WEB_NOTE_ON:" + keyObjects[idx].name);
}
function releaseKeyM(idx){
    if(!pressedKeys.has(idx)) return;
    pressedKeys.delete(idx);
    keyObjects[idx].pressed=false;
    console.log("WEB_NOTE_OFF:" + keyObjects[idx].name);
}

// Map 3D keys to 2D Screen bounding boxes
let keyDepthPx = 12; // FIX: Lowered depth required to trigger note (more sensitive!)
let keyBoxes=Array(keyObjects.length).fill(null);

function projectKey(idx){
    const mesh=keyObjects[idx].keyMesh;
    const wp=new THREE.Vector3();
    wp.setFromMatrixPosition(mesh.matrixWorld);
    const camNdc = wp.clone().project(cam);
    if(Math.abs(camNdc.z) > 1) return null; // behind camera
    
    const W=window.innerWidth, H=window.innerHeight;
    const k=keyObjects[idx];
    const hw=k.black?BW/2:WW/2;
    const hd=k.black?BD/2:WD/2;
    const corners=[
        new THREE.Vector3(wp.x-hw,wp.y,wp.z-hd),
        new THREE.Vector3(wp.x+hw,wp.y,wp.z-hd),
        new THREE.Vector3(wp.x-hw,wp.y,wp.z+hd),
        new THREE.Vector3(wp.x+hw,wp.y,wp.z+hd),
    ];
    let minX=Infinity,maxX=-Infinity,minY=Infinity,maxY=-Infinity;
    corners.forEach(c=>{
        const n=c.clone().project(cam);
        const sx=(n.x*.5+.5)*W, sy=(-n.y*.5+.5)*H;
        minX=Math.min(minX,sx);maxX=Math.max(maxX,sx);
        minY=Math.min(minY,sy);maxY=Math.max(maxY,sy);
    });
    return (minX<maxX&&minY<maxY)?{minX,maxX,minY,maxY}:null;
}

function rebuildKeyBoxes(){
    for(let i=0;i<keyObjects.length;i++) keyBoxes[i]=projectKey(i);
}

function hitKey(sx,sy){
    // Black keys priority
    for(let i=0;i<keyObjects.length;i++){
        if(!keyObjects[i].black) continue;
        const b=keyBoxes[i]; if(!b) continue;
        if(sx>=b.minX&&sx<=b.maxX&&sy>=b.minY&&sy<=b.maxY) return i;
    }
    for(let i=0;i<keyObjects.length;i++){
        if(keyObjects[i].black) continue;
        const b=keyBoxes[i]; if(!b) continue;
        if(sx>=b.minX&&sx<=b.maxX&&sy>=b.minY&&sy<=b.maxY) return i;
    }
    return -1;
}

const FINGERTIPS=[4,8,12,16,20];
const fingerStates={}; 

function processFingertipsForPlay(landmarks,handLabel,W,H){
    FINGERTIPS.forEach((tipIdx,fi)=>{
        const lm=landmarks[tipIdx];
        const sx=(1-lm.x)*W, sy=lm.y*H;
        const fid=handLabel+'_'+fi;
        const kIdx=hitKey(sx,sy);

        if(kIdx>=0){
            if(!fingerStates[fid]){
                fingerStates[fid]={keyIdx:kIdx,entryY:sy,pressed:false};
            } else if(fingerStates[fid].keyIdx===kIdx){
                const delta=sy-fingerStates[fid].entryY;
                if(delta>keyDepthPx && !fingerStates[fid].pressed){
                    fingerStates[fid].pressed=true;
                    pressKeyM(kIdx);
                } else if(delta<keyDepthPx*0.25 && fingerStates[fid].pressed){
                    fingerStates[fid].pressed=false;
                    releaseKeyM(kIdx);
                }
            } else {
                if(fingerStates[fid].pressed) releaseKeyM(fingerStates[fid].keyIdx);
                fingerStates[fid]={keyIdx:kIdx,entryY:sy,pressed:false};
            }
        } else {
            if(fingerStates[fid]&&fingerStates[fid].pressed) releaseKeyM(fingerStates[fid].keyIdx);
            delete fingerStates[fid];
        }
    });
}

function releaseAllFingerKeys(){
    Object.keys(fingerStates).forEach(fid=>{
        if(fingerStates[fid]&&fingerStates[fid].pressed) releaseKeyM(fingerStates[fid].keyIdx);
        delete fingerStates[fid];
    });
}

// ═══════════════════════════════════════════════════════════
//  GESTURE & HAND DRAWING
// ═══════════════════════════════════════════════════════════
function isFist(lms){
    const pairs=[[8,5],[12,9],[16,13],[20,17]];
    let curled=0;
    pairs.forEach(([tip,mcp])=>{
        if(lms[tip].y > lms[mcp].y + 0.03) curled++;
    });
    return curled>=3; 
}

let prevRightPos=null, prevLeftPos=null;
function applyPositionControl(rightLms, leftLms, W, H){
    if(rightLms){
        const rw=rightLms[0];
        const rx=(1-rw.x)*W, ry=rw.y*H;
        if(prevRightPos){
            const dx=rx-prevRightPos.x; const dy=ry-prevRightPos.y;
            pianoGroup.rotation.y += dx*0.010;
            pianoGroup.rotation.x += dy*0.010;
            pianoGroup.rotation.x=Math.max(-Math.PI/2,Math.min(Math.PI/4,pianoGroup.rotation.x));
        }
        prevRightPos={x:rx,y:ry};
    } else prevRightPos=null;

    if(leftLms){
        const lw=leftLms[0];
        const lx=(1-lw.x)*W, ly=lw.y*H;
        if(prevLeftPos){
            const dx=lx-prevLeftPos.x; const dy=ly-prevLeftPos.y;
            pianoGroup.position.x += dx*1.8;
            pianoGroup.position.y -= dy*1.8;
        }
        prevLeftPos={x:lx,y:ly};
    } else prevLeftPos=null;
}

const handCanvas=document.getElementById('handCanvas');
const hctx=handCanvas.getContext('2d');
let showSkeleton=true;
document.getElementById('chkHands').addEventListener('change', e => {
    showSkeleton=e.target.checked;
    if(!showSkeleton) hctx.clearRect(0,0,window.innerWidth,window.innerHeight);
});

const CONN=[
    [0,1],[1,2],[2,3],[3,4],[0,5],[5,6],[6,7],[7,8],
    [0,9],[9,10],[10,11],[11,12],[0,13],[13,14],[14,15],[15,16],
    [0,17],[17,18],[18,19],[19,20],[5,9],[9,13],[13,17],[0,17]
];

function drawHandsAndDebug(results,W,H){
    hctx.clearRect(0,0,W,H);
    if(!showSkeleton) return;

    // DEBUG: Draw the invisible 2D Key Bounding Boxes
    keyBoxes.forEach((b, i) => {
        if(!b) return;
        hctx.strokeStyle = 'rgba(0, 255, 0, 0.3)'; // Green box
        hctx.lineWidth = 1;
        hctx.strokeRect(b.minX, b.minY, b.maxX - b.minX, b.maxY - b.minY);
        
        // If the key is pressed, fill it with red
        if(keyObjects[i].pressed) {
            hctx.fillStyle = 'rgba(255, 0, 0, 0.4)';
            hctx.fillRect(b.minX, b.minY, b.maxX - b.minX, b.maxY - b.minY);
        }
    });

    if(!results.multiHandLandmarks) return;

    results.multiHandLandmarks.forEach((lms,hi)=>{
        const label=results.multiHandedness?.[hi]?.label||'Right';
        const isRight=(label==='Right');
        let col = mode==='POSITION' ? (isRight?'rgba(255,150,0,0.85)':'rgba(0,200,255,0.85)') : 'rgba(0,220,255,0.75)';

        CONN.forEach(([a,b])=>{
            hctx.beginPath(); hctx.moveTo((1-lms[a].x)*W,lms[a].y*H); hctx.lineTo((1-lms[b].x)*W,lms[b].y*H);
            hctx.strokeStyle=col; hctx.lineWidth=1.8; hctx.stroke();
        });

        lms.forEach((lm,li)=>{
            const isTip=FINGERTIPS.includes(li);
            hctx.beginPath(); hctx.arc((1-lm.x)*W,lm.y*H,isTip?6:3,0,Math.PI*2);
            hctx.fillStyle=isTip?col:'rgba(255,255,255,0.55)'; hctx.fill();
        });

        if(isFist(lms)){
            const wx=(1-lms[0].x)*W, wy=lms[0].y*H;
            hctx.beginPath(); hctx.arc(wx,wy,22,0,Math.PI*2);
            hctx.strokeStyle=mode==='POSITION'?'rgba(255,180,0,0.7)':'rgba(255,100,50,0.7)';
            hctx.lineWidth=2; hctx.stroke();
            hctx.fillStyle=mode==='POSITION'?'rgba(255,180,0,0.9)':'rgba(255,100,50,0.9)';
            hctx.font='bold 10px monospace'; hctx.textAlign='center';
            hctx.fillText('✊',wx,wy+36);
        }
    });
}

function onHandResults(results){
    const W=window.innerWidth,H=window.innerHeight;
    rebuildKeyBoxes();

    const hands=results.multiHandLandmarks||[];
    const handedness=results.multiHandedness||[];

    let rightLms=null, leftLms=null;
    hands.forEach((lms,hi)=>{
        const label=handedness[hi]?.label||'Right';
        if(label==='Right') rightLms=lms; else leftLms=lms;
    });

    const rightFist=rightLms?isFist(rightLms):false;
    const leftFist=leftLms?isFist(leftLms):false;

    updateModeToggle(leftFist,rightFist);

    if(mode==='POSITION'){
        releaseAllFingerKeys();
        for(let i=0;i<keyObjects.length;i++) if(keyObjects[i].pressed) releaseKeyM(i);
        if(!bothFistActive) applyPositionControl(rightLms,leftLms,W,H);
    } else {
        prevRightPos=null; prevLeftPos=null;
        if(rightLms) processFingertipsForPlay(rightLms,'R',W,H);
        if(leftLms)  processFingertipsForPlay(leftLms,'L',W,H);
    }

    if(hands.length>0) document.getElementById('camDot').style.background='#0f0';
    else { document.getElementById('camDot').style.background='#fa0'; releaseAllFingerKeys(); }

    drawHandsAndDebug(results,W,H);

    // Update Debug HTML Panel
    document.getElementById('dbgHands').innerText = hands.length;
    document.getElementById('dbgGestures').innerText = (leftFist?"Left Fist ":"") + (rightFist?"Right Fist ":"") || "Open Hands";
}

// ═══════════════════════════════════════════════════════════
//  UI BINDINGS & MEDIAPIPE LOAD
// ═══════════════════════════════════════════════════════════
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

window.externalNote = function(noteName, isPressed) {
    const k = keyObjects.find(ko => ko.name === noteName);
    if(k) k.pressed = isPressed;
};

function loadScript(src){
    return new Promise((res,rej)=>{
        const s=document.createElement('script');
        s.src=src; s.crossOrigin='anonymous';
        s.onload=res; s.onerror=rej;
        document.head.appendChild(s);
    });
}
async function startCamera(){
    const vidEl=document.getElementById('camVideo');
    try{
        const stream=await navigator.mediaDevices.getUserMedia({
            video: { width: { ideal: 1280 }, height: { ideal: 720 } }, 
            audio: false
        });
        vidEl.srcObject=stream; await vidEl.play();
        
        // FIX 1: Only load the core Hands AI. Completely bypass the buggy camera_utils script!
        await loadScript('https://cdn.jsdelivr.net/npm/@mediapipe/hands@0.4.1646424915/hands.js');

        const hands=new Hands({locateFile:f=>'https://cdn.jsdelivr.net/npm/@mediapipe/hands@0.4.1646424915/'+f});
        hands.setOptions({ maxNumHands:2, modelComplexity:1, minDetectionConfidence:0.7, minTrackingConfidence:0.65 });
        hands.onResults(onHandResults);

        await hands.initialize(); // Warm up the AI

        // FIX 2: Our own bulletproof native video loop to feed frames to the AI
        let lastVideoTime = -1;
        async function feedAI() {
            if (!vidEl.paused && !vidEl.ended) {
                if (vidEl.currentTime !== lastVideoTime) {
                    lastVideoTime = vidEl.currentTime;
                    await hands.send({image: vidEl}); // Send the frame!
                }
            }
            requestAnimationFrame(feedAI); // Loop forever
        }
        
        feedAI(); // Start the loop!

    } catch(err){
        document.getElementById('camDot').style.background='#f00';
        let errBox = document.getElementById('noCamera');
        errBox.innerHTML = '<b>Camera Error</b><br>' + err.message + '<br><br>Check OS privacy settings!';
        errBox.style.display='block';
    }
}
startCamera();

const clock=new THREE.Clock();
let frames = 0, lastTime = performance.now();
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

    // FPS Counter logic for Debug Panel
    frames++;
    let now = performance.now();
    if(now - lastTime >= 1000) {
        document.getElementById('dbgFps').innerText = frames;
        frames = 0; lastTime = now;
    }
}
animate();
</script>
</body></html>`
}