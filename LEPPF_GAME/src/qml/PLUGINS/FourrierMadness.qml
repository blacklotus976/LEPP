import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Dialogs 6.5
import QtQuick.Layouts 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: root
    pluginName: "Fourier Painter"
    bgColor: "transparent"

    property bool pageReady: false
    property string selectedImagePath: ""
    property string bwImagePath: "" // Stores the thresholded B&W image from JS

    property int edgeSensitivity: 60
    property int skeletonDetail: 2
    property int targetPoints: 2000
    property int fourierResolution: 88
    property int maxStrokes: 50

    onSuppressNonVitalChanged: {
        if (pageReady) {
            view.runJavaScript(`document.getElementById('ui').style.display = ${suppressNonVital} ? 'none' : 'flex';`);
        }
    }

    property var extractedPath: []
    property var tempPath: []


    function noteToIndex(noteName) {
        var s = noteName.trim()
        if (s.startsWith("petal") || s.startsWith("pedal")) return -1
        var m = s.match(/^([A-Ga-g])([#b]*)(-?\d+)$/)
        if (!m) return -1
        var lpc = {C:0,D:2,E:4,F:5,G:7,A:9,B:11}
        var pc = lpc[m[1].toUpperCase()]
        if (pc === undefined) return -1
        for (var i = 0; i < m[2].length; i++) {
            if (m[2][i] === '#') pc++; else pc--
        }
        pc = ((pc % 12) + 12) % 12
        var midi = (parseInt(m[3], 10) + 1) * 12 + pc
        if (midi < 21 || midi > 108) return -1
        return midi - 21
    }

    function onNoteEvent(note, isPressed) {
        if (!pageReady) return
        var idx = noteToIndex(note)
        if (idx < 0) return
        view.runJavaScript(isPressed ? "noteOn(" + idx + ")" : "noteOff(" + idx + ")")
    }

    FileDialog {
        id: imagePicker
        title: "Select Image for Fourier Analysis"
        nameFilters: ["Image files (*.png *.jpg *.jpeg *.bmp)"]
        onAccepted: {
            root.selectedImagePath = selectedFile.toString();
            configPopup.open();
        }
    }

    Popup {
        id: configPopup
        anchors.centerIn: parent
        width: 540
        height: 760
        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose

        background: Rectangle {
            color: "#0a0a0a"
            border.color: "#0ff"
            border.width: 2
            radius: 10
        }

        onOpened: {
            root.extractedPath = [];
            root.tempPath = [];
            root.bwImagePath = "";
            targetCanvas.requestPaint();
            view.runJavaScript(`analyzeImage("${root.selectedImagePath}", ${root.edgeSensitivity}, ${root.skeletonDetail}, ${root.targetPoints}, ${root.fourierResolution}, ${root.maxStrokes})`);
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 20
            spacing: 12

            Text {
                text: "FOURIER PIECEWISE EXTRACTION"
                color: "#0ff"
                font.bold: true
                font.pixelSize: 18
                font.family: "Monospace"
                Layout.alignment: Qt.AlignHCenter
            }

            Rectangle {
                Layout.fillWidth: true; Layout.preferredHeight: 180
                color: "#fff"; border.color: "#ccc"; radius: 6; clip: true
                Image {
                    anchors.fill: parent; anchors.margins: 5
                    source: root.bwImagePath !== "" ? root.bwImagePath : root.selectedImagePath;
                    fillMode: Image.PreserveAspectFit; cache: false
                }
                Text { anchors.bottom: parent.bottom; anchors.right: parent.right; anchors.margins: 8; text: "SOURCE (THRESHOLDED)"; color: "#888"; font.pixelSize: 10 }
            }

            Rectangle {
                Layout.fillWidth: true; Layout.preferredHeight: 220
                color: "#fff"; border.color: "#ccc"; border.width: 1; radius: 6; clip: true
                Canvas {
                    id: targetCanvas
                    anchors.fill: parent
                    renderTarget: Canvas.Image
                    onPaint: {
                        var ctx = getContext("2d");
                        ctx.clearRect(0,0,width,height);
                        if (!root.extractedPath || root.extractedPath.length < 2) return;

                        var cx = width / 2;
                        var cy = height / 2;

                        var minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
                        for(var i=0; i<root.extractedPath.length; i++) {
                            var p = root.extractedPath[i];
                            if(p.lift) continue;
                            if(p.x < minX) minX = p.x; if(p.x > maxX) maxX = p.x;
                            if(p.y < minY) minY = p.y; if(p.y > maxY) maxY = p.y;
                        }
                        var spanX = maxX - minX || 1;
                        var spanY = maxY - minY || 1;
                        var scale = Math.min(width/spanX, height/spanY) * 0.85;

                        // Draw lifts (faint gray)
                        ctx.beginPath();
                        ctx.strokeStyle = "rgba(0, 0, 0, 0.15)";
                        ctx.lineWidth = 1.0;
                        var isFirst = true;
                        for (var j = 0; j < root.extractedPath.length; j++) {
                            var pt = root.extractedPath[j];
                            var px = (pt.x * scale) + cx;
                            var py = (pt.y * scale) + cy;
                            if (isFirst) { ctx.moveTo(px, py); isFirst = false; }
                            else { ctx.lineTo(px, py); }
                        }
                        ctx.stroke();

                        // Draw actual strokes (solid black)
                        ctx.beginPath();
                        ctx.strokeStyle = "#000";
                        ctx.lineWidth = 1.5;
                        isFirst = true;
                        for (var k = 0; k < root.extractedPath.length; k++) {
                            var ptk = root.extractedPath[k];
                            var pxk = (ptk.x * scale) + cx;
                            var pyk = (ptk.y * scale) + cy;

                            if (ptk.lift) {
                                isFirst = true;
                            } else {
                                if (isFirst) { ctx.moveTo(pxk, pyk); isFirst = false; }
                                else { ctx.lineTo(pxk, pyk); }
                            }
                        }
                        ctx.stroke();
                    }
                }
                Text { anchors.bottom: parent.bottom; anchors.right: parent.right; anchors.margins: 8; text: "PREVIEW (Black=Stroke, Faint=Air Jump)"; color: "#888"; font.pixelSize: 10 }
            }

            GridLayout {
                columns: 2; columnSpacing: 20; rowSpacing: 10; Layout.fillWidth: true

                Text { text: "Edge Sensitivity:"; color: "#888"; font.family: "Monospace" }
                TextField {
                    text: root.edgeSensitivity.toString(); Layout.fillWidth: true; color: "#0ff"
                    background: Rectangle { color: "#111"; border.color: "#333" }
                    onTextChanged: root.edgeSensitivity = parseInt(text) || 60
                }

                Text { text: "Line Thinning (Grid):"; color: "#888"; font.family: "Monospace" }
                TextField {
                    text: root.skeletonDetail.toString(); Layout.fillWidth: true; color: "#0ff"
                    background: Rectangle { color: "#111"; border.color: "#333" }
                    onTextChanged: root.skeletonDetail = parseInt(text) || 2
                }

                Text { text: "Fourier Needles:"; color: "#0ff"; font.family: "Monospace"; font.bold: true }
                TextField {
                    text: root.fourierResolution.toString(); Layout.fillWidth: true; color: "#0ff"
                    background: Rectangle { color: "#022"; border.color: "#0aa" }
                    onTextChanged: root.fourierResolution = parseInt(text) || 88
                }

                Text { text: "Max Strokes (1=Line, 50=HD):"; color: "#f0f"; font.family: "Monospace"; font.bold: true }
                TextField {
                    text: root.maxStrokes.toString(); Layout.fillWidth: true; color: "#f0f"
                    background: Rectangle { color: "#202"; border.color: "#a0a" }
                    onTextChanged: root.maxStrokes = parseInt(text) || 50
                }
            }

            RowLayout {
                Layout.fillWidth: true; Layout.preferredHeight: 45; spacing: 10
                Button {
                    text: "UPDATE PREVIEW"
                    Layout.fillWidth: true
                    onClicked: {
                        root.extractedPath = [];
                        root.tempPath = [];
                        root.bwImagePath = "";
                        targetCanvas.requestPaint();
                        view.runJavaScript(`analyzeImage("${root.selectedImagePath}", ${root.edgeSensitivity}, ${root.skeletonDetail}, ${root.targetPoints}, ${root.fourierResolution}, ${root.maxStrokes})`);
                    }
                }
                Button {
                    text: "CONFIRM & PAINT"
                    highlighted: true
                    Layout.fillWidth: true
                    onClicked: {
                        view.runJavaScript("startPainting()");
                        configPopup.close();
                    }
                }
            }

            Button { text: "CANCEL"; Layout.fillWidth: true; flat: true; onClicked: configPopup.close() }
        }
    }

    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "transparent"
        settings.localContentCanAccessFileUrls: true
        settings.localContentCanAccessRemoteUrls: true
        settings.showScrollBars: false
        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus) {
                root.pageReady = true;
                // --- ADD THIS LINE ---
                view.runJavaScript(`document.getElementById('ui').style.display = ${root.suppressNonVital} ? 'none' : 'flex';`);
            }
        }
    }

    Component.onCompleted: {
        var html = `<!DOCTYPE html><html><head><meta charset='utf-8'><style>
*{margin:0;padding:0;box-sizing:border-box}
html,body{width:100%;height:100%;overflow:hidden;background:transparent !important;cursor:crosshair;}
canvas{position:fixed;top:0;left:0;width:100%;height:100%}
#ui{
  position:fixed;top:0;left:0;right:0;
  display:flex;align-items:center;gap:12px;
  padding:8px 14px;
  background:rgba(10,10,10,0.9);
  border-bottom:1px solid #333;
  z-index:10; font:11px monospace; color:#aaa;
}
#ui input[type=number]{width:65px;background:#050505;border:1px solid #444; color:#0ff;padding:2px 4px;border-radius:3px;font:11px monospace}
#ui input[type=range]{width:70px;cursor:pointer}
#ui button{font:10px monospace;padding:3px 8px;border:1px solid #555; background:#111;color:#aaa;cursor:pointer;border-radius:3px}
#ui button:hover{background:#222;color:#0ff;border-color:#0ff}
.bmain{background:#003333!important;color:#0ff!important;border-color:#0ff!important;font-weight:bold!important}
#zoomBadge{color:#0ff;font-weight:bold;min-width:90px}
.status{color:#0f0;font-size:10px;margin-left:auto; display:flex; align-items:center; gap:10px}
#progressBar{width:150px; height:8px; background:#222; border-radius:4px; border:1px solid #444; overflow:hidden; display:none}
#progressFill{width:0%; height:100%; background:linear-gradient(90deg, #008888, #00ffff); transition:width 0.05s}
</style></head><body>
<canvas id='trail'></canvas>
<canvas id='arms'></canvas>

<div id='ui'>
  <label>R₀ <input type='number' id='inR0' value='1200'></label>
  <label>÷n <input type='number' id='inN' value='1.035' step='0.001'></label>
  <button id='btnApply'>Reset Manual</button>
  <span style='color:#333'>|</span>
  <div id='zoomBadge'>ZOOM: 50%</div>
  <label>PAINT SPEED <input type='range' id='spdR' min='0.1' max='1000' step='0.1' value='12'></label>
  <button id='btnSpeedMode'>Mode: Freq</button> <!-- ADD THIS LINE -->
  <!-- ADD THIS BLOCK -->
  <button id='btnAdsr'>ADSR: OFF</button>
  <span id='adsrControls' style='display:none; gap:4px; font-size:10px;'>
    A<input type='number' id='inA' value='0.5' step='0.1' style='width:45px'>
    D<input type='number' id='inD' value='1.0' step='0.1' style='width:45px'>
    S<input type='number' id='inS' value='0.0' step='0.1' max='1' style='width:45px'>
    R<input type='number' id='inR' value='2.0' step='0.1' style='width:45px'>
  </span>
  <span style='color:#333'>|</span>
  <button id='btnCircles'>Circles: ON</button> <!-- ADD THIS BUTTON -->
  <span style='color:#333'>|</span>
  <button id='btnImg' class="bmain">1. IMPORT PHOTO</button>
  <button id='clr'>CLEAR</button>
  <div id="status" class="status">
    <span id="statusTxt">MANUAL PIANO</span>
    <div id="progressBar"><div id="progressFill"></div></div>
  </div>
</div>

<script>
var MAX_ARMS = 4500;
var PIANO_KEYS = 88;
var N = PIANO_KEYS; 

var angle = new Float64Array(MAX_ARMS);
var omega = new Float64Array(MAX_ARMS);
var held  = new Uint8Array(MAX_ARMS);
var radii = new Float64Array(MAX_ARMS);
var colors = [];

window.paintMode = 'manual'; 
window.multiStrokeData = [];
window.fourierLiftMap = []; 
var currentStrokeIdx = 0;
var fourierData = null;

var progress = 0;
var isPainting = false;
var paintedPoints = []; 
var useFreqSpeed = true;
var activePaintColor = 'rgba(0, 255, 255, 0.8)';
// --- ADD THESE VARIABLES ---
var useAdsr = false;
var showCircles = true;
var adsrA = 0.5, adsrD = 1.0, adsrS = 0.0, adsrR = 2.0; // S=0 means it naturally quiets down if overheld!
var noteState = new Uint8Array(MAX_ARMS); // 0:idle, 1:attack, 2:decay, 3:sustain, 4:release
var envVal = new Float64Array(MAX_ARMS);
var releaseEnv = new Float64Array(MAX_ARMS);
// ---------------------------

var isTransitioning = false;
var transitionProgress = 0;
var startAngles = new Float64Array(MAX_ARMS);
var endAngles = new Float64Array(MAX_ARMS);
var startRadii = new Float64Array(MAX_ARMS);
var endRadii = new Float64Array(MAX_ARMS);

function hslToRgb(h, s, l) {
    let r, g, b;
    if (s === 0) r = g = b = l;
    else {
        const hue2rgb = (p, q, t) => {
            if (t < 0) t += 1; if (t > 1) t -= 1;
            if (t < 1/6) return p + (q - p) * 6 * t;
            if (t < 1/2) return q;
            if (t < 2/3) return p + (q - p) * (2/3 - t) * 6;
            return p;
        };
        const q = l < 0.5 ? l * (1 + s) : l + s - l * s;
        const p = 2 * l - q;
        r = hue2rgb(p, q, h + 1/3); g = hue2rgb(p, q, h); b = hue2rgb(p, q, h - 1/3);
    }
    return 'rgb(' + Math.round(r*255) + ',' + Math.round(g*255) + ',' + Math.round(b*255) + ')';
}
for (let i = 0; i < MAX_ARMS; i++) colors[i] = hslToRgb(1 - ((i%PIANO_KEYS) / PIANO_KEYS), 1, 0.5);

var zoomLevel = 0.5, subSteps = 30, baseSpeed = 12.0, decayK = 0.994;
var trailEl = document.getElementById('trail'), armsEl = document.getElementById('arms');
var tc = trailEl.getContext('2d'), ac = armsEl.getContext('2d');
var W, H, CX, CY;

function resize() {
    W = window.innerWidth; H = window.innerHeight;
    CX = W / 2; CY = H / 2;
    trailEl.width = armsEl.width = W; trailEl.height = armsEl.height = H;
    document.getElementById('zoomBadge').textContent = "ZOOM: " + Math.round(zoomLevel * 100) + "%";
}
resize();
window.addEventListener('resize', resize);

window.addEventListener('wheel', e => {
    let factor = e.deltaY < 0 ? 1.1 : 0.9;
    zoomLevel = Math.max(0.001, Math.min(100, zoomLevel * factor));
    document.getElementById('zoomBadge').textContent = "ZOOM: " + Math.round(zoomLevel * 100) + "%";
}, { passive: true });

function dft(points, maxFreqs) {
    const X = [];
    const total = points.length;
    for (let k = 0; k < maxFreqs; k++) {
        let re = 0, im = 0;
        let freq = k - Math.floor(maxFreqs/2);
        for (let n = 0; n < total; n++) {
            let phi = (2 * Math.PI * freq * n) / total;
            re += points[n].x * Math.cos(phi) + points[n].y * Math.sin(phi);
            im += -points[n].x * Math.sin(phi) + points[n].y * Math.cos(phi);
        }
        re /= total; im /= total;
        X.push({ freq: freq, amp: Math.sqrt(re*re + im*im), phase: Math.atan2(im, re) });
    }
    return X.sort((a,b) => b.amp - a.amp);
}

window.analyzeImage = function(url, threshold, gridThinning, resTarget, requestedHarmonics, maxStrokes) {
    const img = new Image();
    img.onload = function() {
        const S = 400;
        const procCanvas = document.createElement('canvas');
        procCanvas.width = procCanvas.height = S;
        const pctx = procCanvas.getContext('2d');

        pctx.fillStyle = '#fff'; pctx.fillRect(0,0,S,S);
        var ar = img.width/img.height, dw = ar>1?S:S*ar, dh = ar>1?S/ar:S;
        pctx.drawImage(img, (S-dw)/2, (S-dh)/2, dw, dh);

        const imgData = pctx.getImageData(0, 0, S, S);
        const pixels = imgData.data;
        const rawPoints = [];

        // Luminance Extraction & Create B&W Data for Preview
        for(let y=0; y<S; y+=1) {
            for(let x=0; x<S; x+=1) {
                let i = (y * S + x) * 4;
                let lum = (pixels[i]*0.3 + pixels[i+1]*0.59 + pixels[i+2]*0.11);
                let isInk = lum < threshold;
                if(isInk) {
                    rawPoints.push({x: x - S/2, y: y - S/2});
                    pixels[i] = 0; pixels[i+1] = 0; pixels[i+2] = 0; pixels[i+3] = 255;
                } else {
                    pixels[i] = 255; pixels[i+1] = 255; pixels[i+2] = 255; pixels[i+3] = 255;
                }
            }
        }
        
        pctx.putImageData(imgData, 0, 0);
        let bwDataUrl = procCanvas.toDataURL("image/png");
        console.log("BW_IMAGE:" + bwDataUrl);

        const gridS = Math.max(1, gridThinning);
        const cols = Math.ceil(S/gridS);
        const cellMap = new Array(cols * cols).fill(null);

        for(let i=0; i<rawPoints.length; i++) {
            let p = rawPoints[i];
            let gx = Math.floor((p.x + S/2)/gridS);
            let gy = Math.floor((p.y + S/2)/gridS);
            let idx = gy * cols + gx;
            if(!cellMap[idx]) cellMap[idx] = { sumX: p.x, sumY: p.y, count: 1 };
            else { cellMap[idx].sumX += p.x; cellMap[idx].sumY += p.y; cellMap[idx].count++; }
        }

        let thinnedPoints = [];
        for(let i=0; i<cellMap.length; i++) {
            if(cellMap[i]) thinnedPoints.push({ x: (cellMap[i].sumX / cellMap[i].count), y: (cellMap[i].sumY / cellMap[i].count) });
        }

        let unvisited = thinnedPoints.slice();
        let segments = [];
        let gapDistSq = 16; 

        while(unvisited.length > 0) {
            let currSegment = [];
            let curr = unvisited.pop();
            currSegment.push(curr);

            let searching = true;
            while(searching) {
                searching = false;
                let bestIdx = -1, bestD = Infinity;

                for(let i=unvisited.length-1; i>=0; i--) {
                    let cand = unvisited[i];
                    let d = Math.pow(cand.x - curr.x, 2) + Math.pow(cand.y - curr.y, 2);
                    if (d < bestD) { bestD = d; bestIdx = i; }
                    if (d <= 2) break; 
                }

                if (bestIdx !== -1 && bestD <= gapDistSq) {
                    curr = unvisited.splice(bestIdx, 1)[0];
                    currSegment.push(curr);
                    searching = true;
                }
            }
            if (currSegment.length > 4) segments.push(currSegment);
        }

        segments.sort((a,b) => b.length - a.length);
        
        window.multiStrokeData = [];
        var reconstructedPath = [];
        let actualHarmonics = Math.min(requestedHarmonics, MAX_ARMS);

        if (maxStrokes <= 1) {
            window.paintMode = 'continuous';
            let limit = Math.min(500, segments.length);
            let validStrokes = segments.slice(0, limit);

            var orderedStrokes = [];
            if(validStrokes.length > 0) {
                orderedStrokes.push(validStrokes[0]);
                validStrokes.splice(0, 1);
                while(validStrokes.length > 0) {
                    let tail = orderedStrokes[orderedStrokes.length - 1];
                    let tailPt = tail[tail.length - 1];
                    let bestSegIdx = -1, bestD = Infinity, connectToHead = true;
                    
                    for(let i=0; i<validStrokes.length; i++) {
                        let seg = validStrokes[i];
                        let dHead = Math.hypot(seg[0].x - tailPt.x, seg[0].y - tailPt.y);
                        let dTail = Math.hypot(seg[seg.length-1].x - tailPt.x, seg[seg.length-1].y - tailPt.y);
                        if (dHead < bestD) { bestD = dHead; bestSegIdx = i; connectToHead = true; }
                        if (dTail < bestD) { bestD = dTail; bestSegIdx = i; connectToHead = false; }
                    }
                    let nextSeg = validStrokes.splice(bestSegIdx, 1)[0];
                    if (!connectToHead) nextSeg.reverse();
                    orderedStrokes.push(nextSeg);
                }
            }

            let continuousPath = [];
            for(let i=0; i<orderedStrokes.length; i++) {
                let seg = orderedStrokes[i];
                for(let j=0; j<seg.length; j++) continuousPath.push({x: seg[j].x, y: seg[j].y, lift: false});
                
                let nextSeg = orderedStrokes[(i+1) % orderedStrokes.length];
                let pA = seg[seg.length-1];
                let pB = nextSeg[0];
                let dist = Math.hypot(pB.x - pA.x, pB.y - pA.y);
                if (dist > 0) {
                    let jumpSamples = Math.max(3, Math.floor(dist / 5)); 
                    for(let s=1; s<jumpSamples; s++) {
                        let t = s/jumpSamples;
                        continuousPath.push({x: pA.x + (pB.x-pA.x)*t, y: pA.y + (pB.y-pA.y)*t, lift: true});
                    }
                }
            }

            let totalLen = 0;
            for(let i=0; i<continuousPath.length-1; i++) totalLen += Math.hypot(continuousPath[i+1].x - continuousPath[i].x, continuousPath[i+1].y - continuousPath[i].y);
            
            let step = totalLen / resTarget;
            let sampled = [];
            let liftMap = [];
            let acc = 0;
            let lp = continuousPath[0];
            sampled.push({x: lp.x, y: lp.y});
            liftMap.push(lp.lift ? 1 : 0);
            
            for(let i=0; i<continuousPath.length-1; i++) {
                let p1 = continuousPath[i];
                let p2 = continuousPath[i+1];
                let d = Math.hypot(p2.x - p1.x, p2.y - p1.y);
                if (d === 0) continue;
                let dirX = (p2.x - p1.x) / d; let dirY = (p2.y - p1.y) / d;
                
                let segAcc = 0;
                while(acc + (d - segAcc) >= step) {
                    let advance = step - acc;
                    segAcc += advance;
                    sampled.push({ x: p1.x + dirX * segAcc, y: p1.y + dirY * segAcc });
                    liftMap.push(p2.lift ? 1 : 0);
                    acc = 0;
                }
                acc += (d - segAcc);
            }
            sampled.push({x: continuousPath[0].x, y: continuousPath[0].y});
            liftMap.push(0);

            fourierData = dft(sampled, actualHarmonics);
            window.fourierLiftMap = liftMap;

            for(let st = 0; st <= 1000; st++) {
                let t = st / 1000;
                let px = 0, py = 0;
                for(let i=0; i<fourierData.length; i++) {
                    let f = fourierData[i];
                    let ang = 2 * Math.PI * f.freq * t + f.phase;
                    px += f.amp * Math.cos(ang); py += f.amp * Math.sin(ang);
                }
                let mIdx = Math.min(liftMap.length-1, Math.floor(t * liftMap.length));
                reconstructedPath.push({x: px, y: py, lift: liftMap[mIdx] === 1});
            }

        } else {
            window.paintMode = 'multistroke';
            let limit = Math.min(maxStrokes, segments.length);
            let validStrokes = segments.slice(0, limit);

            var orderedStrokes = [];
            if(validStrokes.length > 0) {
                orderedStrokes.push(validStrokes[0]);
                validStrokes.splice(0, 1);
                while(validStrokes.length > 0) {
                    let tail = orderedStrokes[orderedStrokes.length - 1];
                    let tailPt = tail[tail.length - 1];
                    let bestSegIdx = -1, bestD = Infinity, connectToHead = true;
                    
                    for(let i=0; i<validStrokes.length; i++) {
                        let seg = validStrokes[i];
                        let dHead = Math.hypot(seg[0].x - tailPt.x, seg[0].y - tailPt.y);
                        let dTail = Math.hypot(seg[seg.length-1].x - tailPt.x, seg[seg.length-1].y - tailPt.y);
                        if (dHead < bestD) { bestD = dHead; bestSegIdx = i; connectToHead = true; }
                        if (dTail < bestD) { bestD = dTail; bestSegIdx = i; connectToHead = false; }
                    }
                    let nextSeg = validStrokes.splice(bestSegIdx, 1)[0];
                    if (!connectToHead) nextSeg.reverse();
                    orderedStrokes.push(nextSeg);
                }
            }

            for (let s = 0; s < orderedStrokes.length; s++) {
                let seg = orderedStrokes[s];
                let fbPath = [];
                for(let i=0; i<seg.length; i++) fbPath.push({x: seg[i].x, y: seg[i].y});
                for(let i=seg.length-2; i>0; i--) fbPath.push({x: seg[i].x, y: seg[i].y});

                let totalLen = 0;
                for(let i=0; i<fbPath.length-1; i++) totalLen += Math.hypot(fbPath[i+1].x - fbPath[i].x, fbPath[i+1].y - fbPath[i].y);
                
                let ptsPerStroke = Math.max(80, Math.floor(resTarget / limit));
                let step = totalLen / ptsPerStroke;
                
                let sampled = [];
                let acc = 0; let lp = fbPath[0];
                sampled.push(lp);
                for(let i=1; i<fbPath.length; i++) {
                    let d = Math.hypot(fbPath[i].x - lp.x, fbPath[i].y - lp.y);
                    acc += d;
                    while(acc >= step) {
                        let advance = step - (acc - d);
                        let dirX = (fbPath[i].x - lp.x) / d;
                        let dirY = (fbPath[i].y - lp.y) / d;
                        sampled.push({x: lp.x + dirX * advance, y: lp.y + dirY * advance});
                        acc -= step;
                    }
                    lp = fbPath[i];
                }
                sampled.push(sampled[0]);

                let strokeDFT = dft(sampled, actualHarmonics);
                window.multiStrokeData.push({ data: strokeDFT });

                reconstructedPath.push({lift: true});
                for(let st = 0; st <= 60; st++) {
                    let t = (st / 60) * 0.5; 
                    let px = 0, py = 0;
                    for(let i=0; i<strokeDFT.length; i++) {
                        let f = strokeDFT[i];
                        let ang = 2 * Math.PI * f.freq * t + f.phase;
                        px += f.amp * Math.cos(ang); py += f.amp * Math.sin(ang);
                    }
                    reconstructedPath.push({x: px, y: py, lift: false});
                }
            }
        }

        var chunk = [];
        for (var k = 0; k < reconstructedPath.length; k++) {
            chunk.push(reconstructedPath[k]); 
            if (chunk.length >= 100 || k === reconstructedPath.length - 1) {
                console.log("PREVIEW_CHUNK:" + JSON.stringify(chunk));
                chunk = [];
            }
        }
        console.log("PREVIEW_DONE");
    };
    img.src = url;
};

window.loadStroke = function(idx) {
    if (!window.multiStrokeData || window.multiStrokeData.length === 0) return;
    let chunkInfo = window.multiStrokeData[idx];
    fourierData = chunkInfo.data;
    N = fourierData.length;

    let R0_scale = (parseFloat(document.getElementById('inR0').value) / 100) || 12;
    for(let i=0; i<N; i++) {
        endRadii[i] = fourierData[i].amp * (R0_scale / 2);
        endAngles[i] = fourierData[i].phase;
        
        if (!isTransitioning) continue;
        while(endAngles[i] - startAngles[i] > Math.PI) endAngles[i] -= 2*Math.PI;
        while(endAngles[i] - startAngles[i] < -Math.PI) endAngles[i] += 2*Math.PI;
    }
}

window.startPainting = function() {
    isPainting = true;
    isTransitioning = false;
    progress = 0;
    
    paintedPoints.push({lift: true, color: activePaintColor});
    
    for(let i=0; i<MAX_ARMS; i++) { radii[i] = 0; omega[i] = 0; angle[i] = 0; held[i] = 0; }

    if (window.paintMode === 'multistroke') {
        if(!window.multiStrokeData || window.multiStrokeData.length === 0) return;
        currentStrokeIdx = 0;
        window.loadStroke(currentStrokeIdx);
        for(let i=0; i<N; i++) { radii[i] = endRadii[i]; angle[i] = endAngles[i]; }
        document.getElementById('statusTxt').textContent = "STROKE 1 / " + window.multiStrokeData.length + " (" + N + " ARMS)";
    } else {
        if(!fourierData) return;
        N = fourierData.length;
        let R0_scale = (parseFloat(document.getElementById('inR0').value) / 100) || 12;
        for(let i=0; i<N; i++) radii[i] = fourierData[i].amp * (R0_scale / 2);
        document.getElementById('statusTxt').textContent = "PAINTING CONTINUOUS (" + N + " ARMS)";
    }
    
    document.getElementById('progressBar').style.display = "block";
};

var lastTs = null;
function loop(ts) {
    requestAnimationFrame(loop);
    if (lastTs === null) { lastTs = ts; return; }
    var dt = Math.min(ts - lastTs, 50);
    lastTs = ts;

    // PAPER LOGIC: White background for drawing mode, black for manual piano
    // PAPER LOGIC: (Background is now transparent via CSS)
    // let isPaper = (window.paintMode !== 'manual');
    let isPaper = false; 
    document.documentElement.style.backgroundColor = "transparent"; // Makes the HTML node transparent
    document.body.style.backgroundColor = "transparent";
    // document.body.style.backgroundColor = isPaper ? '#fff' : '#000';

    let subDt = dt / subSteps;
    var drawColor = '#0af';
    var anyMoving = false;

    for (let s = 0; s < subSteps; s++) {
        if(isPainting) {
            if (window.paintMode === 'multistroke') {
                if (isTransitioning) {
                    transitionProgress += (baseSpeed * 0.001) / subSteps; 
                    if(transitionProgress >= 1.0) {
                        isTransitioning = false;
                        progress = 0;
                        for(let i=0; i<N; i++) radii[i] = endRadii[i];
                        paintedPoints.push({lift: true});
                    } else {
                        let t = transitionProgress;
                        let smooth_t = t * t * (3 - 2 * t);
                        for(let i=0; i<N; i++) {
                            angle[i] = startAngles[i] + (endAngles[i] - startAngles[i]) * smooth_t;
                            radii[i] = startRadii[i] + (endRadii[i] - startRadii[i]) * smooth_t;
                        }
                        anyMoving = true;
                    }
                } else {
                    progress += (baseSpeed * 0.0005 * 2.0) / subSteps; 
                    if (progress >= 0.5) {
                        currentStrokeIdx++;
                        if (currentStrokeIdx >= window.multiStrokeData.length) {
                            isPainting = false;
                            window.paintMode = 'finished';
                            document.getElementById('statusTxt').textContent = "FINISHED";
                            document.getElementById('progressBar').style.display = "none";
                            for(let i=0; i<N; i++) angle[i] = (2 * Math.PI * fourierData[i].freq * progress) + fourierData[i].phase;
                            anyMoving = true;
                            break; 
                        }
                        
                        isTransitioning = true;
                        transitionProgress = 0;
                        for(let i=0; i<N; i++) { startAngles[i] = angle[i]; startRadii[i] = radii[i]; }
                        
                        window.loadStroke(currentStrokeIdx);
                        paintedPoints.push({lift: true}); 
                        document.getElementById('statusTxt').textContent = "STROKE " + (currentStrokeIdx+1) + " / " + window.multiStrokeData.length;
                        continue; 
                    }
                    let barVal = progress / 0.5;
                    document.getElementById('progressFill').style.width = (barVal * 100) + "%";
                    for(let i=0; i<N; i++) angle[i] = (2 * Math.PI * fourierData[i].freq * progress) + fourierData[i].phase;
                    anyMoving = true;
                }
            } else {
                // Continuous Line Mode
                progress += (baseSpeed * 0.0005) / subSteps;
                if(progress >= 1.0) {
                    progress = 1.0; 
                    isPainting = false;
                    window.paintMode = 'finished';
                    document.getElementById('statusTxt').textContent = "FINISHED";
                    document.getElementById('progressBar').style.display = "none";
                    for(let i=0; i<N; i++) angle[i] = (2 * Math.PI * fourierData[i].freq * progress) + fourierData[i].phase;
                    anyMoving = true;
                    break;
                }
                document.getElementById('progressFill').style.width = (progress * 100) + "%";

                for(let i=0; i<N; i++) angle[i] = (2 * Math.PI * fourierData[i].freq * progress) + fourierData[i].phase;
                anyMoving = true;
            }
        } else {
            if (window.paintMode === 'manual') {
                if (!useAdsr) {
                    // --- ZERO-OVERHEAD ORIGINAL LOGIC ---
                    for (var i = 0; i < N; i++) {
                        var freqFactor = useFreqSpeed ? Math.pow(2, (i - 36) / 12) : 1.0;
                        var tgtW = (2 * Math.PI * (baseSpeed * 0.05) / 1000) * freqFactor;
                        if (held[i]) {
                            omega[i] += (tgtW - omega[i]) * Math.min(1, subDt * 0.02);
                            anyMoving = true;
                            drawColor = colors[i];
                        } else {
                            omega[i] *= Math.pow(decayK, subDt);
                            if (Math.abs(omega[i]) < 1e-10) omega[i] = 0;
                            else anyMoving = true;
                        }
                        angle[i] += omega[i] * subDt;
                    }
                } else {
                    // --- FULL ADSR ENVELOPE LOGIC ---
                    let dt_sec = subDt / 1000.0;
                    for (var i = 0; i < N; i++) {
                        var freqFactor = useFreqSpeed ? Math.pow(2, (i - 36) / 12) : 1.0;
                        var tgtW = (2 * Math.PI * (baseSpeed * 0.05) / 1000) * freqFactor;
                        
                        if (noteState[i] === 1) { // 1: Attack
                            envVal[i] += (adsrA <= 0.01) ? 1.0 : (dt_sec / adsrA);
                            if (envVal[i] >= 1.0) { envVal[i] = 1.0; noteState[i] = 2; }
                        } else if (noteState[i] === 2) { // 2: Decay
                            envVal[i] -= (1.0 - adsrS) * ((adsrD <= 0.01) ? 1.0 : (dt_sec / adsrD));
                            if (envVal[i] <= adsrS) { envVal[i] = adsrS; noteState[i] = 3; }
                        } else if (noteState[i] === 3) { // 3: Sustain
                            envVal[i] = adsrS;
                        } else if (noteState[i] === 4) { // 4: Release
                            envVal[i] -= releaseEnv[i] * ((adsrR <= 0.01) ? 1.0 : (dt_sec / adsrR));
                            if (envVal[i] <= 0) { envVal[i] = 0; noteState[i] = 0; }
                        } else { // 0: Idle
                            envVal[i] = 0;
                        }

                        omega[i] = tgtW * envVal[i];
                        
                        if (envVal[i] > 0.001) {
                            anyMoving = true;
                            drawColor = colors[i];
                        }
                        angle[i] += omega[i] * subDt;
                    }
                }
            }
        }

        if (anyMoving) {
            var tx = 0, ty = 0;
            for (var i = 0; i < N; i++) {
                tx += radii[i] * Math.cos(angle[i]);
                ty += radii[i] * Math.sin(angle[i]);
            }
            
            let isLift = false;
            if (isPainting) {
                if (window.paintMode === 'continuous' && window.fourierLiftMap) {
                    let mIdx = Math.min(window.fourierLiftMap.length - 1, Math.floor(progress * window.fourierLiftMap.length));
                    isLift = window.fourierLiftMap[mIdx] === 1;
                } else if (window.paintMode === 'multistroke') {
                    isLift = isTransitioning;
                }
            }

            let lastPt = paintedPoints.length > 0 ? paintedPoints[paintedPoints.length - 1] : null;

            if (isLift) {
                if (!lastPt || !lastPt.lift) paintedPoints.push({lift: true, color: activePaintColor});
            } else {
                if (!lastPt || lastPt.lift || Math.abs(lastPt.x - tx) > 0.5 || Math.abs(lastPt.y - ty) > 0.5) {
                    paintedPoints.push({x: tx, y: ty, lift: false, color: isPainting ? activePaintColor : drawColor});
                }
            }
            
        }
    }

    tc.clearRect(0, 0, W, H);
    tc.clearRect(0, 0, W, H);
    if (paintedPoints.length > 1) {
        tc.save();
        tc.translate(CX, CY);
        tc.scale(zoomLevel, zoomLevel);
        
        tc.lineWidth = 1.5 / zoomLevel; 
        tc.lineCap = 'round';
        tc.lineJoin = 'round';
        
        let currentPathColor = null;
        let isFirst = true;
        let lastX = 0, lastY = 0;
        
        for(let i=0; i<paintedPoints.length; i++) {
            let pt = paintedPoints[i];
            if (pt.lift) { 
                if (currentPathColor !== null) { tc.stroke(); currentPathColor = null; }
                isFirst = true; 
                continue; 
            }
            
            let targetColor = pt.color || 'rgba(0, 255, 255, 0.8)';
            
            if (currentPathColor !== targetColor) {
                if (currentPathColor !== null) tc.stroke();
                tc.beginPath();
                tc.strokeStyle = targetColor;
                currentPathColor = targetColor;
                if (!isFirst) {
                    tc.moveTo(lastX, lastY);
                } else {
                    tc.moveTo(pt.x, pt.y);
                    isFirst = false;
                }
            }
            tc.lineTo(pt.x, pt.y);
            lastX = pt.x;
            lastY = pt.y;
        }
        if (currentPathColor !== null) tc.stroke();
        tc.restore();
    }

    ac.clearRect(0, 0, W, H);
    ac.save(); 
    ac.translate(CX, CY);
    ac.scale(zoomLevel, zoomLevel);

    var tipX = new Float64Array(N + 1);
    var tipY = new Float64Array(N + 1);
    tipX[0] = 0; tipY[0] = 0;
    for (var i = 0; i < N; i++) {
        tipX[i+1] = tipX[i] + radii[i] * Math.cos(angle[i]);
        tipY[i+1] = tipY[i] + radii[i] * Math.sin(angle[i]);
    }

    for (var i = 0; i < N; i++) {
        if (radii[i] < 0.2) continue;
        
        // --- ADD showCircles TOGGLE ---
        if (showCircles && (isPainting || held[i] || Math.abs(omega[i]) > 0.01 || window.paintMode === 'finished')) {
            ac.beginPath(); ac.arc(tipX[i], tipY[i], radii[i], 0, Math.PI * 2);
            if (isPaper) {
                ac.strokeStyle = (window.paintMode === 'finished') ? 'rgba(0,0,0,0.01)' : (isTransitioning ? 'rgba(0,0,0,0.02)' : 'rgba(0,0,0,0.08)');
            } else {
                ac.strokeStyle = isPainting ? 'rgba(255,255,255,0.03)' : (held[i] ? colors[i] : 'rgba(100,100,100,0.1)');
            }
            ac.lineWidth = 0.5 / zoomLevel; ac.stroke();
        }
        ac.beginPath(); ac.moveTo(tipX[i], tipY[i]); ac.lineTo(tipX[i+1], tipY[i+1]);
        if (isPaper) {
            ac.strokeStyle = (window.paintMode === 'finished') ? 'rgba(0,0,0,0.03)' : (isTransitioning ? 'rgba(0,0,0,0.08)' : 'rgba(0,0,0,0.2)');
        } else {
            ac.strokeStyle = isPainting ? 'rgba(0, 255, 255, 0.3)' : (held[i] ? colors[i] : 'rgba(200, 200, 200, 0.2)');
        }
        ac.lineWidth = (i === N-1) ? 2.5/zoomLevel : 1.0/zoomLevel;
        ac.stroke();
    }

    if(paintedPoints.length > 0) {
        let lastPt = paintedPoints[paintedPoints.length - 1];
        if(!lastPt.lift && !isTransitioning) {
            ac.beginPath(); ac.arc(lastPt.x, lastPt.y, 6/zoomLevel, 0, Math.PI*2);
            if (isPaper) {
                ac.fillStyle = activePaintColor;
                ac.shadowBlur = 0;
            } else {
                ac.fillStyle = (isPainting || window.paintMode === 'finished') ? activePaintColor : '#224';
                if(isPainting || window.paintMode === 'finished') { ac.shadowColor=activePaintColor; ac.shadowBlur=15; }
                else ac.shadowBlur=0;
            }
            ac.fill();
        }
    }
    ac.restore();
}

function buildRadii(R0, n_factor) {
    isPainting = false; window.paintMode = 'manual'; progress = 0; 
    paintedPoints.push({lift: true, color: activePaintColor});
    
    document.getElementById('statusTxt').textContent = "MANUAL PIANO (88)";
    document.getElementById('progressBar').style.display = "none";
    N = PIANO_KEYS;
    let factor = parseFloat(n_factor), startR = parseFloat(R0);
    for (var i = 0; i < MAX_ARMS; i++) {
        radii[i] = (i < N) ? startR * Math.pow(1 / factor, i) : 0;
        omega[i] = 0; angle[i] = 0; held[i] = 0;
    }
}
document.getElementById('btnApply').addEventListener('click', () => {
    buildRadii(document.getElementById('inR0').value, document.getElementById('inN').value);
});

buildRadii(1200, 1.035);

function noteOn(i)  { 
    if (window.paintMode !== 'manual') {
        buildRadii(document.getElementById('inR0').value, document.getElementById('inN').value);
    }
    if (i >= 0 && i < N) {
        held[i] = 1; 
        activePaintColor = colors[i];
        if (useAdsr) noteState[i] = 1; // Trigger Attack Phase
    }
}
function noteOff(i) { 
    if (i >= 0 && i < N) {
        held[i] = 0;
        if (useAdsr) {
            noteState[i] = 4; // Trigger Release Phase
            releaseEnv[i] = envVal[i]; // Store current momentum to release from
        }
    } 
}
function clearTrail() { paintedPoints = []; progress = 0; tc.clearRect(0,0,W,H); }

document.getElementById('spdR').addEventListener('input', e => { baseSpeed = +e.target.value; });
document.getElementById('btnSpeedMode').addEventListener('click', e => {
    useFreqSpeed = !useFreqSpeed;
    e.target.textContent = useFreqSpeed ? "Mode: Freq" : "Mode: Const";
});
document.getElementById('clr').addEventListener('click', clearTrail);
document.getElementById('btnImg').addEventListener('click', () => console.log("TRIGGER_PICKER"));
document.getElementById('btnAdsr').addEventListener('click', e => {
    useAdsr = !useAdsr;
    e.target.textContent = useAdsr ? "ADSR: ON" : "ADSR: OFF";
    document.getElementById('adsrControls').style.display = useAdsr ? 'flex' : 'none';
    if (!useAdsr) { // Reset envelopes if turned off mid-swing
        for(let i=0; i<N; i++) { noteState[i]=0; envVal[i]=0; }
    }
});
document.getElementById('inA').addEventListener('input', e => adsrA = Math.max(0, parseFloat(e.target.value)));
document.getElementById('inD').addEventListener('input', e => adsrD = Math.max(0, parseFloat(e.target.value)));
document.getElementById('inS').addEventListener('input', e => adsrS = Math.max(0, Math.min(1, parseFloat(e.target.value))));
document.getElementById('inR').addEventListener('input', e => adsrR = Math.max(0, parseFloat(e.target.value)));
document.getElementById('btnCircles').addEventListener('click', e => {
    showCircles = !showCircles;
    e.target.textContent = showCircles ? "Circles: ON" : "Circles: OFF";
});
requestAnimationFrame(loop);
var lastTs=null;
<\/script></body></html>`
        view.loadHtml(html, "file:///")
    }

    Connections {
        target: view
        function onJavaScriptConsoleMessage(level, message, lineNumber, sourceID) {
            if (message === "TRIGGER_PICKER") {
                imagePicker.open();
            } else if (message.startsWith("BW_IMAGE:")) {
                root.bwImagePath = message.substring(9);
            } else if (message.startsWith("PREVIEW_CHUNK:")) {
                var json = message.substring(14);
                var arr = JSON.parse(json);
                root.tempPath = root.tempPath.concat(arr);
            } else if (message === "PREVIEW_DONE") {
                root.extractedPath = root.tempPath;
                root.tempPath = [];
                targetCanvas.requestPaint();
            }
        }
    }
}
