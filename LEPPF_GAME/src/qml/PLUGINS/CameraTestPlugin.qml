import QtQuick 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: root
    pluginName: "3D Piano Vision"
    property bool pageReady: false

    function onNoteEvent(note, isPressed) {
        if (!pageReady) return
        view.runJavaScript("externalNote('" + note + "'," + (isPressed?"true":"false") + ")")
    }

    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "black"
        settings.showScrollBars: false
        // settings.mediaAudioCapture: true
        // settings.mediaVideoCapture: true
        onFeaturePermissionRequested: function(url, feature) {
            grantFeaturePermission(url, feature, true)
        }
        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus)
                root.pageReady = true
        }
    }

    Component.onCompleted: {
        var html = `<!DOCTYPE html><html><head><meta charset='utf-8'>
<style>
*{margin:0;padding:0;box-sizing:border-box}
html,body{width:100%;height:100%;overflow:hidden;background:#000;font-family:monospace}
#camVideo{position:fixed;top:0;left:0;width:100%;height:100%;object-fit:cover;
  transform:scaleX(-1);opacity:0.4;z-index:0}
#threeCanvas{position:fixed;top:0;left:0;width:100%;height:100%;z-index:1;pointer-events:none}
#handCanvas{position:fixed;top:0;left:0;width:100%;height:100%;z-index:2;pointer-events:none}

/* Mode banner */
#modeBanner{
  position:fixed;top:0;left:0;right:0;height:38px;
  display:flex;align-items:center;justify-content:center;gap:16px;
  font:bold 12px monospace;letter-spacing:2px;z-index:20;
  transition:background 0.3s,color 0.3s;
  background:rgba(0,0,0,0.85);border-bottom:1px solid #222;
}
#modeLabel{transition:color 0.3s}
#modeHint{font-size:9px;font-weight:normal;color:#444;letter-spacing:1px}
#camDot{width:7px;height:7px;border-radius:50%;background:#333;flex-shrink:0;margin-right:-8px}

/* Chord display */
#chordDisplay{
  position:fixed;top:46px;left:50%;transform:translateX(-50%);
  font:bold 26px monospace;color:rgba(0,210,255,0.95);
  text-shadow:0 0 24px #0cf;pointer-events:none;z-index:15;letter-spacing:4px;
  min-height:32px;
}

/* Note log — left side */
#noteLog{
  position:fixed;left:10px;top:46px;width:200px;max-height:60vh;
  overflow-y:auto;background:rgba(0,0,0,0.78);
  border:1px solid #111;border-radius:5px;padding:8px;z-index:15;
  scrollbar-width:thin;scrollbar-color:#1a1a1a #000;
}
#noteLog h4{color:#222;font-size:9px;letter-spacing:2px;margin-bottom:5px;text-transform:uppercase}
.nl{font-size:11px;padding:2px 0;border-bottom:1px solid #0a0a0a;white-space:nowrap;transition:opacity 1s}
.nl.on{color:#0fa}
.nl.off{color:#445}

/* Settings — right side */
#settings{
  position:fixed;right:10px;top:46px;width:190px;
  background:rgba(0,0,0,0.78);border:1px solid #111;border-radius:5px;
  padding:10px;z-index:15;font:10px monospace;color:#555;
}
#settings h4{color:#333;font-size:9px;letter-spacing:2px;margin-bottom:8px;text-transform:uppercase}
.sr{display:flex;align-items:center;gap:8px;margin-bottom:6px}
.sr label{min-width:72px;color:#444}
.sr input[type=range]{flex:1;cursor:pointer}
.sr span{min-width:32px;text-align:right;color:#666}

/* No camera */
#noCamera{
  position:fixed;top:50%;left:50%;transform:translate(-50%,-50%);
  background:#060606;border:1px solid #222;border-radius:8px;
  padding:30px 40px;text-align:center;color:#444;
  font:13px monospace;line-height:2.2;z-index:30;display:none;
}
#noCamera b{color:#333;font-size:15px}
</style>
</head><body>

<video id='camVideo' autoplay playsinline muted></video>
<canvas id='threeCanvas'></canvas>
<canvas id='handCanvas'></canvas>

<div id='modeBanner'>
  <div id='camDot'></div>
  <span id='modeLabel' style='color:#0fa'>● PLAY MODE</span>
  <span id='modeHint'>both fists → position mode</span>
</div>

<div id='chordDisplay'></div>

<div id='noteLog'>
  <h4>note log</h4>
  <div id='logItems'></div>
</div>

<div id='settings'>
  <h4>settings</h4>
  <div class='sr'>
    <label>cam opacity</label>
    <input type='range' id='sOpac' min='0' max='90' value='40'>
    <span id='sOpacV'>40%</span>
  </div>
  <div class='sr'>
    <label>key depth</label>
    <input type='range' id='sDepth' min='3' max='35' value='12'>
    <span id='sDepthV'>12</span>
  </div>
  <div class='sr'>
    <label>show skeleton</label>
    <input type='checkbox' id='sHands' checked>
  </div>
</div>

<div id='noCamera'>
  <b>No Camera Found</b><br>
  This plugin requires a webcam.<br>
  Connect a camera and reload.
</div>

<script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'></script>
<script>
// ═══════════════════════════════════════════════════════════
//  PIANO LAYOUT — 88 keys A0–C8
// ═══════════════════════════════════════════════════════════
const MIDI_MIN=21, MIDI_MAX=108;
const PCN=['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'];
const BLACK_PCS=new Set([1,3,6,8,10]);

function midiName(m){ return PCN[((m%12)+12)%12]+(Math.floor(m/12)-1); }
function isBlack(m){ return BLACK_PCS.has(((m%12)+12)%12); }

// Count white keys before midi note
function whitesBefore(m){
    let c=0;
    for(let i=MIDI_MIN;i<m;i++) if(!isBlack(i)) c++;
    return c;
}

const TOTAL_WHITES=52;
// Key geometry (world units)
const WW=23, WD=120, WH=14;   // white: width, depth, height
const BW=14, BD=76,  BH=10;   // black: width, depth, height (shorter)
const PIANO_W=TOTAL_WHITES*WW; // total keyboard width

// Build key array
const keys=[];
for(let m=MIDI_MIN;m<=MIDI_MAX;m++){
    const blk=isBlack(m);
    const wi=whitesBefore(m);
    let x;
    if(!blk){
        x = wi*WW - PIANO_W/2 + WW/2;
    } else {
        // Black key sits between two adjacent white keys.
        // Fine-tune offset per pitch class so gaps look correct.
        x = wi*WW - PIANO_W/2 + WW;
        const pc=((m%12)+12)%12;
        // Nudge: C#/D# group vs F#/G#/A# group have different spacing
        const fine={1:-2.5, 3:2.5, 6:-3.5, 8:0, 10:3.5};
        x += (fine[pc]||0);
    }
    keys.push({midi:m, black:blk, x, pressed:false});
}

// ═══════════════════════════════════════════════════════════
//  THREE.JS SCENE
// ═══════════════════════════════════════════════════════════
const threeCanvas=document.getElementById('threeCanvas');
const renderer=new THREE.WebGLRenderer({canvas:threeCanvas,antialias:true,alpha:true});
renderer.setPixelRatio(Math.min(window.devicePixelRatio,2));
renderer.shadowMap.enabled=true;
renderer.shadowMap.type=THREE.PCFSoftShadowMap;

const scene=new THREE.Scene();
const cam=new THREE.PerspectiveCamera(40,1,1,8000);
cam.position.set(0,420,820);
cam.lookAt(0,0,0);

// Lighting
scene.add(new THREE.AmbientLight(0xffffff,0.5));
const sun=new THREE.DirectionalLight(0xffffff,1.1);
sun.position.set(400,600,500);
sun.castShadow=true;
sun.shadow.mapSize.set(2048,2048);
sun.shadow.camera.left=-1000; sun.shadow.camera.right=1000;
sun.shadow.camera.top=600;  sun.shadow.camera.bottom=-600;
scene.add(sun);
const fill=new THREE.DirectionalLight(0x8899ff,0.35);
fill.position.set(-300,200,-200);
scene.add(fill);
const back=new THREE.DirectionalLight(0xffeedd,0.2);
back.position.set(0,-100,-400);
scene.add(back);

// Piano group
const pianoGroup=new THREE.Group();
scene.add(pianoGroup);

// Casing (the piano body)
const casingMesh=new THREE.Mesh(
    new THREE.BoxGeometry(PIANO_W+36, WH+16, WD+22),
    new THREE.MeshPhongMaterial({color:0x0d0d0d,shininess:120,specular:0x333333})
);
casingMesh.position.set(0,-(WH/2+8),0);
casingMesh.receiveShadow=true;
pianoGroup.add(casingMesh);

// Key materials
const MAT={
    wh: new THREE.MeshPhongMaterial({color:0xf5f3ed,shininess:180,specular:0x999999}),
    whP:new THREE.MeshPhongMaterial({color:0xd8d4c8,shininess:60}),
    bl: new THREE.MeshPhongMaterial({color:0x0e0e0e,shininess:280,specular:0x444444}),
    blP:new THREE.MeshPhongMaterial({color:0x2a2a2a,shininess:80}),
    // Highlight colours when pressed
    hlW:new THREE.MeshPhongMaterial({color:0x88ddff,shininess:120,emissive:0x003344}),
    hlB:new THREE.MeshPhongMaterial({color:0x004466,shininess:200,emissive:0x001122}),
};

const keyMeshes=[];
const keyRestY=[];  // resting Y position for each key mesh

keys.forEach((k)=>{
    let geo,mat,restY,zOff;
    if(!k.black){
        geo = new THREE.BoxGeometry(WW-1, WH, WD);
        mat = MAT.wh;
        restY = WH/2;
        zOff  = 0;
    } else {
        geo = new THREE.BoxGeometry(BW, BH, BD);
        mat = MAT.bl;
        // Black keys sit on TOP of white keys, shifted towards the back
        restY = WH + BH/2;
        zOff  = -(WD/2 - BD/2) - 2; // recessed towards back
    }
    const mesh=new THREE.Mesh(geo,mat);
    mesh.position.set(k.x, restY, zOff);
    mesh.castShadow=true;
    mesh.receiveShadow=true;
    pianoGroup.add(mesh);
    keyMeshes.push(mesh);
    keyRestY.push(restY);
});

// Initial piano transform — angled nicely so you can see the keys
pianoGroup.position.set(0,-100,-180);
pianoGroup.rotation.x=THREE.MathUtils.degToRad(-22);
pianoGroup.rotation.y=0;

function onResize(){
    const W=window.innerWidth,H=window.innerHeight;
    renderer.setSize(W,H);
    cam.aspect=W/H; cam.updateProjectionMatrix();
    document.getElementById('handCanvas').width=W;
    document.getElementById('handCanvas').height=H;
}
onResize();
window.addEventListener('resize',onResize);

// Animate key press depth
const PRESS_DEPTH=5; // world units key travels down

function animateKeys(){
    keys.forEach((k,i)=>{
        const target=keyRestY[i]+(k.pressed?-PRESS_DEPTH:0);
        keyMeshes[i].position.y += (target - keyMeshes[i].position.y)*0.25;
    });
}

// ═══════════════════════════════════════════════════════════
//  MODE STATE MACHINE
// ═══════════════════════════════════════════════════════════
// Two modes:
//   PLAY     — both hands play notes
//   POSITION — right hand rotates piano, left hand moves piano
//
// Transition: both hands simultaneously make a fist.
// To avoid accidental trigger: both must be fists at the same time,
// then BOTH must open (any non-fist) before the mode can toggle again.
// This means you can't accidentally retrigger by holding fists.

let mode = 'PLAY'; // 'PLAY' | 'POSITION'
let bothFistActive = false;   // are both currently fisting (for position control)?
let bothFistLatch = false;    // latched: waiting for both to open before toggling again

const modeLabel=document.getElementById('modeLabel');
const modeHint=document.getElementById('modeHint');
const banner=document.getElementById('modeBanner');

function setMode(m){
    mode=m;
    if(m==='POSITION'){
        modeLabel.style.color='#fa0';
        modeLabel.textContent='⚙ POSITION MODE';
        modeHint.textContent='right=rotate · left=move · both fists again to lock & return to play';
        banner.style.background='rgba(30,15,0,0.92)';
        // Release all playing notes
        for(let i=0;i<keys.length;i++) if(keys[i].pressed) releaseKey(i);
    } else {
        modeLabel.style.color='#0fa';
        modeLabel.textContent='● PLAY MODE';
        modeHint.textContent='both fists → position mode';
        banner.style.background='rgba(0,0,0,0.85)';
    }
}

// Called each frame with current fist states
function updateModeToggle(leftIsFist, rightIsFist){
    const bothFist = leftIsFist && rightIsFist;

    if(bothFist && !bothFistLatch){
        // Both fists just activated and we're not latched
        if(!bothFistActive){
            // First frame both are fist — start the "hold" timer
            bothFistActive=true;
            fistHoldStart=performance.now();
        } else if(performance.now()-fistHoldStart > 600){
            // Held for 600ms → toggle mode
            bothFistLatch=true; // prevent re-trigger until both open
            bothFistActive=false;
            setMode(mode==='PLAY'?'POSITION':'PLAY');
        }
    } else if(!bothFist){
        bothFistActive=false;
        // Clear latch once both open
        if(bothFistLatch && !leftIsFist && !rightIsFist){
            bothFistLatch=false;
        }
    }
}
let fistHoldStart=0;

// ═══════════════════════════════════════════════════════════
//  NOTE PRESS / RELEASE
// ═══════════════════════════════════════════════════════════
const pressedKeys=new Set();

function pressKey(idx){
    if(idx<0||idx>=keys.length) return;
    if(pressedKeys.has(idx)) return;
    pressedKeys.add(idx);
    keys[idx].pressed=true;
    keyMeshes[idx].material=keys[idx].black?MAT.hlB:MAT.hlW;
    appendLog(midiName(keys[idx].midi),true);
    updateChord();
}

function releaseKey(idx){
    if(idx<0||idx>=keys.length) return;
    if(!pressedKeys.has(idx)) return;
    pressedKeys.delete(idx);
    keys[idx].pressed=false;
    keyMeshes[idx].material=keys[idx].black?MAT.bl:MAT.wh;
    appendLog(midiName(keys[idx].midi),false);
    updateChord();
}

// External note from QML keyboard
function externalNote(noteName,isPressed){
    const mm=noteName.trim().match(/^([A-Ga-g])([#b]*)(-?\d+)$/);
    if(!mm) return;
    const lpc={C:0,D:2,E:4,F:5,G:7,A:9,B:11};
    let pc=lpc[mm[1].toUpperCase()];
    for(const c of mm[2]) pc+=c==='#'?1:-1;
    pc=((pc%12)+12)%12;
    const midi=(parseInt(mm[3])+1)*12+pc;
    const idx=keys.findIndex(k=>k.midi===midi);
    if(idx<0) return;
    if(isPressed) pressKey(idx); else releaseKey(idx);
}

// ═══════════════════════════════════════════════════════════
//  CHORD DETECTION
// ═══════════════════════════════════════════════════════════
const CM={
    '0,4,7':'','0,3,7':'m','0,4,7,10':'7','0,4,7,11':'M7',
    '0,3,7,10':'m7','0,3,7,11':'mM7','0,4,8':'aug','0,3,6':'dim',
    '0,3,6,9':'dim7','0,3,6,10':'ø7','0,5,7':'sus4','0,2,7':'sus2',
    '0,4,7,9':'6','0,3,7,9':'m6','0,2,4,7':'add9'
};
const chordEl=document.getElementById('chordDisplay');
function updateChord(){
    const midis=[...pressedKeys].map(i=>keys[i].midi);
    if(midis.length===0){chordEl.textContent='';return;}
    if(midis.length===1){chordEl.textContent=midiName(midis[0]);return;}
    const seen={},pcs=[];
    midis.forEach(m=>{const p=((m%12)+12)%12;if(!seen[p]){seen[p]=1;pcs.push(p);}});
    pcs.sort((a,b)=>a-b);
    for(const r of pcs){
        const ivs=pcs.map(p=>(p-r+12)%12).sort((a,b)=>a-b).join(',');
        if(CM[ivs]!==undefined){chordEl.textContent=PCN[r]+CM[ivs];return;}
    }
    chordEl.textContent=pcs.map(p=>PCN[p]).join(' ');
}

// ═══════════════════════════════════════════════════════════
//  NOTE LOG
// ═══════════════════════════════════════════════════════════
const logItems=document.getElementById('logItems');
function appendLog(name,on){
    const el=document.createElement('div');
    el.className='nl '+(on?'on':'off');
    el.textContent=(on?'▶ ':'◀ ')+name+(on?' pressed':' released');
    logItems.prepend(el);
    // Fade out old entries
    [...logItems.children].forEach((c,i)=>{
        c.style.opacity=Math.max(0.15, 1-i*0.06);
    });
    while(logItems.children.length>60) logItems.lastChild.remove();
}

// ═══════════════════════════════════════════════════════════
//  KEY HIT DETECTION — project 3D keys to screen
// ═══════════════════════════════════════════════════════════
let keyDepthPx=12;
const fingerStates={}; // fid → {keyIdx, entryY, pressed}

function projectKey(idx){
    const mesh=keyMeshes[idx];
    const wp=new THREE.Vector3();
    wp.setFromMatrixPosition(mesh.matrixWorld);
    const ndc=wp.clone().project(cam);
    const W=window.innerWidth,H=window.innerHeight;
    // Project corners to get screen bounding box
    const k=keys[idx];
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
        if(Math.abs(n.z)>1) return;
        const sx=(n.x*.5+.5)*W, sy=(-n.y*.5+.5)*H;
        minX=Math.min(minX,sx);maxX=Math.max(maxX,sx);
        minY=Math.min(minY,sy);maxY=Math.max(maxY,sy);
    });
    return (minX<maxX&&minY<maxY)?{minX,maxX,minY,maxY}:null;
}

// Cache key boxes — rebuild every frame
let keyBoxes=Array(keys.length).fill(null);
function rebuildKeyBoxes(){
    for(let i=0;i<keys.length;i++) keyBoxes[i]=projectKey(i);
}

function hitKey(sx,sy){
    // Black keys take priority
    for(let i=0;i<keys.length;i++){
        if(!keys[i].black) continue;
        const b=keyBoxes[i]; if(!b) continue;
        if(sx>=b.minX&&sx<=b.maxX&&sy>=b.minY&&sy<=b.maxY) return i;
    }
    for(let i=0;i<keys.length;i++){
        if(keys[i].black) continue;
        const b=keyBoxes[i]; if(!b) continue;
        if(sx>=b.minX&&sx<=b.maxX&&sy>=b.minY&&sy<=b.maxY) return i;
    }
    return -1;
}

const FINGERTIPS=[4,8,12,16,20];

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
                if(delta>keyDepthPx&&!fingerStates[fid].pressed){
                    fingerStates[fid].pressed=true;
                    pressKey(kIdx);
                } else if(delta<keyDepthPx*0.25&&fingerStates[fid].pressed){
                    fingerStates[fid].pressed=false;
                    releaseKey(kIdx);
                }
            } else {
                if(fingerStates[fid].pressed) releaseKey(fingerStates[fid].keyIdx);
                fingerStates[fid]={keyIdx:kIdx,entryY:sy,pressed:false};
            }
        } else {
            if(fingerStates[fid]&&fingerStates[fid].pressed) releaseKey(fingerStates[fid].keyIdx);
            delete fingerStates[fid];
        }
    });
}

function releaseAllFingerKeys(){
    Object.keys(fingerStates).forEach(fid=>{
        if(fingerStates[fid]&&fingerStates[fid].pressed) releaseKey(fingerStates[fid].keyIdx);
        delete fingerStates[fid];
    });
}

// ═══════════════════════════════════════════════════════════
//  GESTURE CLASSIFICATION
// ═══════════════════════════════════════════════════════════
// Classify a single hand: is it a fist?
function isFist(lms){
    // All four fingertips should be BELOW their MCPs (curled)
    const pairs=[[8,5],[12,9],[16,13],[20,17]];
    let curled=0;
    pairs.forEach(([tip,mcp])=>{
        // In image coords, y increases downward, so tip.y > mcp.y means curled
        if(lms[tip].y > lms[mcp].y + 0.03) curled++;
    });
    return curled>=3; // at least 3 of 4 fingers curled
}

// ═══════════════════════════════════════════════════════════
//  PIANO POSITION CONTROL (POSITION mode)
// ═══════════════════════════════════════════════════════════
let prevRightPos=null, prevLeftPos=null;

function applyPositionControl(rightLms, leftLms, W, H){
    // Right hand: wrist position → rotate piano
    if(rightLms){
        const rw=rightLms[0];
        const rx=(1-rw.x)*W, ry=rw.y*H;
        if(prevRightPos){
            const dx=rx-prevRightPos.x;
            const dy=ry-prevRightPos.y;
            pianoGroup.rotation.y += dx*0.010;
            pianoGroup.rotation.x += dy*0.010;
            // Clamp x rotation to sensible range
            pianoGroup.rotation.x=Math.max(-Math.PI/2,Math.min(Math.PI/4,pianoGroup.rotation.x));
        }
        prevRightPos={x:rx,y:ry};
    } else {
        prevRightPos=null;
    }

    // Left hand: wrist position → translate piano
    if(leftLms){
        const lw=leftLms[0];
        const lx=(1-lw.x)*W, ly=lw.y*H;
        if(prevLeftPos){
            const dx=lx-prevLeftPos.x;
            const dy=ly-prevLeftPos.y;
            pianoGroup.position.x += dx*1.8;
            pianoGroup.position.y -= dy*1.8;
        }
        prevLeftPos={x:lx,y:ly};
    } else {
        prevLeftPos=null;
    }
}

// ═══════════════════════════════════════════════════════════
//  HAND DRAWING
// ═══════════════════════════════════════════════════════════
const handCanvas=document.getElementById('handCanvas');
const hctx=handCanvas.getContext('2d');
let showSkeleton=true;

const CONN=[
    [0,1],[1,2],[2,3],[3,4],
    [0,5],[5,6],[6,7],[7,8],
    [0,9],[9,10],[10,11],[11,12],
    [0,13],[13,14],[14,15],[15,16],
    [0,17],[17,18],[18,19],[19,20],
    [5,9],[9,13],[13,17],[0,17]
];

function drawHands(results,W,H){
    hctx.clearRect(0,0,W,H);
    if(!showSkeleton||!results.multiHandLandmarks) return;

    results.multiHandLandmarks.forEach((lms,hi)=>{
        const label=results.multiHandedness?.[hi]?.label||'Right';
        const isRight=(label==='Right');
        // In POSITION mode: right=orange, left=cyan; in PLAY: both cyan
        let col;
        if(mode==='POSITION'){
            col=isRight?'rgba(255,150,0,0.85)':'rgba(0,200,255,0.85)';
        } else {
            col='rgba(0,220,255,0.75)';
        }

        CONN.forEach(([a,b])=>{
            hctx.beginPath();
            hctx.moveTo((1-lms[a].x)*W,lms[a].y*H);
            hctx.lineTo((1-lms[b].x)*W,lms[b].y*H);
            hctx.strokeStyle=col; hctx.lineWidth=1.8;
            hctx.stroke();
        });

        lms.forEach((lm,li)=>{
            const isTip=FINGERTIPS.includes(li);
            hctx.beginPath();
            hctx.arc((1-lm.x)*W,lm.y*H,isTip?6:3,0,Math.PI*2);
            hctx.fillStyle=isTip?col:'rgba(255,255,255,0.55)';
            hctx.fill();
        });

        // Draw fist indicator
        if(isFist(lms)){
            hctx.beginPath();
            const wx=(1-lms[0].x)*W, wy=lms[0].y*H;
            hctx.arc(wx,wy,22,0,Math.PI*2);
            hctx.strokeStyle=mode==='POSITION'?'rgba(255,180,0,0.7)':'rgba(255,100,50,0.7)';
            hctx.lineWidth=2; hctx.stroke();
            hctx.fillStyle='rgba(0,0,0,0)'; hctx.fill();
            hctx.fillStyle=mode==='POSITION'?'rgba(255,180,0,0.9)':'rgba(255,100,50,0.9)';
            hctx.font='bold 10px monospace';
            hctx.textAlign='center';
            hctx.fillText('✊',wx,wy+36);
        }
    });
}

// ═══════════════════════════════════════════════════════════
//  MEDIAPIPE RESULTS HANDLER
// ═══════════════════════════════════════════════════════════
const dot=document.getElementById('camDot');

function onHandResults(results){
    const W=window.innerWidth,H=window.innerHeight;

    // Rebuild key screen boxes every frame (piano may have moved)
    rebuildKeyBoxes();

    const hands=results.multiHandLandmarks||[];
    const handedness=results.multiHandedness||[];

    // Separate left/right
    let rightLms=null, leftLms=null;
    hands.forEach((lms,hi)=>{
        const label=handedness[hi]?.label||'Right';
        if(label==='Right') rightLms=lms;
        else leftLms=lms;
    });

    // Classify fists
    const rightFist=rightLms?isFist(rightLms):false;
    const leftFist=leftLms?isFist(leftLms):false;

    // Mode toggle logic
    updateModeToggle(leftFist,rightFist);

    if(mode==='POSITION'){
        // Release all playing notes immediately
        releaseAllFingerKeys();
        for(let i=0;i<keys.length;i++) if(keys[i].pressed) releaseKey(i);
        // Apply position control only when NOT in the toggle gesture
        if(!bothFistActive){
            applyPositionControl(rightLms,leftLms,W,H);
        }
    } else {
        // PLAY mode — both hands play
        prevRightPos=null; prevLeftPos=null;
        if(rightLms) processFingertipsForPlay(rightLms,'R',W,H);
        if(leftLms)  processFingertipsForPlay(leftLms,'L',W,H);
    }

    // Camera status dot
    if(hands.length>0){
        dot.style.background='#0f0';
    } else {
        dot.style.background='#fa0';
        releaseAllFingerKeys();
    }

    drawHands(results,W,H);
}

// ═══════════════════════════════════════════════════════════
//  MEDIAPIPE LOAD
// ═══════════════════════════════════════════════════════════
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
    const txt=document.querySelector('#modeBanner #modeHint');

    try{
        // Check camera presence
        const devices=await navigator.mediaDevices.enumerateDevices();
        if(!devices.some(d=>d.kind==='videoinput')){
            document.getElementById('noCamera').style.display='block';
            return;
        }

        const stream=await navigator.mediaDevices.getUserMedia({
            video:{facingMode:'user',width:{ideal:1280},height:{ideal:720}},
            audio:false
        });
        vidEl.srcObject=stream;
        await vidEl.play();
        dot.style.background='#fa0';

        // Load MediaPipe
        await loadScript('https://cdn.jsdelivr.net/npm/@mediapipe/hands@0.4.1646424915/hands.js');
        await loadScript('https://cdn.jsdelivr.net/npm/@mediapipe/camera_utils@0.3.1632090706/camera_utils.js');

        const hands=new Hands({
            locateFile:f=>'https://cdn.jsdelivr.net/npm/@mediapipe/hands@0.4.1646424915/'+f
        });
        hands.setOptions({
            maxNumHands:2,
            modelComplexity:1,
            minDetectionConfidence:0.70,
            minTrackingConfidence:0.65
        });
        hands.onResults(onHandResults);

        const mpCam=new Camera(vidEl,{
            onFrame:async()=>{ await hands.send({image:vidEl}); },
            width:1280,height:720
        });
        mpCam.start();

    } catch(err){
        dot.style.background='#f00';
        if(err.name==='NotAllowedError'){
            modeHint.textContent='camera permission denied';
        } else if(err.name==='NotFoundError'){
            document.getElementById('noCamera').style.display='block';
        } else {
            modeHint.textContent='camera error: '+err.message;
        }
    }
}
startCamera();

// ═══════════════════════════════════════════════════════════
//  RENDER LOOP
// ═══════════════════════════════════════════════════════════
function animate(){
    requestAnimationFrame(animate);
    animateKeys();
    renderer.render(scene,cam);
}
animate();

// ═══════════════════════════════════════════════════════════
//  SETTINGS WIRING
// ═══════════════════════════════════════════════════════════
function wire(id,valId,suffix,cb){
    const el=document.getElementById(id);
    const vl=valId?document.getElementById(valId):null;
    el.addEventListener('input',()=>{
        if(vl) vl.textContent=el.value+suffix;
        cb(el.type==='checkbox'?el.checked:+el.value);
    });
}
wire('sOpac','sOpacV','%',v=>{ document.getElementById('camVideo').style.opacity=v/100; });
wire('sDepth','sDepthV','',v=>{ keyDepthPx=v; });
wire('sHands',null,'',v=>{ showSkeleton=v; });
</script>
</body></html>`

        view.loadHtml(html, "about:blank")
    }
}
