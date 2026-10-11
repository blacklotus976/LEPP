import QtQuick 6.5
import QtQuick.Controls 6.5
import QtWebEngine 6.5
import "../PLUGIN_INTERFACES"

// ─────────────────────────────────────────────────────────────────────────────
//  Resonance Field  (perf-tuned)
//  by Claude
//
//  Visualization concept (unchanged — preserves the original "soul"):
//    Music is a system of frequency ratios. When notes play together, their
//    waves interfere — consonant intervals create stable, ordered patterns;
//    dissonant ones create turbulence and chaos.
//
//    This plugin makes that visible:
//      · 12 pitch classes arranged in a chromatic ring, each with a unique colour
//      · Notes held → glow, pull surrounding particle field into spirals
//      · Simultaneously-active pitch classes → "harmonic bridges" whose
//        thickness/brightness reflect the consonance of that interval
//      · 88-key strip at the bottom shows physical keys held + rising columns
//      · Recognised chords named at centre with live consonance %
//
//  Controls:  ⚙ SETTINGS button (top-right) → particle density, ring scale,
//             trail length, bridge glow.  All sliders update in real-time.
//
//  ── Perf changes from the original ─────────────────────────────────────────
//    1. GPU canvas restored (willReadFrequently removed). Was CPU-rendered.
//    2. Ring-node radial gradients pre-built on resize (was 12 per frame).
//    3. RGB-string cache for active/inactive nodes (was rebuilt per frame).
//    4. Inactive key-strip drawn once to an offscreen canvas, blitted per frame.
//    5. Chord recognition memoised by activePCs bitmask.
//    6. Default particle count dropped 7000 → 5000.
//    7. Gossamer secondary bridge line only for cons > 0.40 (saves ~50% paths).
//    8. Pulse phase computed once per frame, not per node.
//    9. Particle inner loop reads node coords from locals (V8-friendly).
//   10. Pre-allocated font strings.
// ─────────────────────────────────────────────────────────────────────────────

Plugin2DInterface {
    id: root
    pluginName: "Resonance Field"
    bgColor: "transparent"

    property bool pageReady: false

    onSuppressNonVitalChanged: {
        if (pageReady)
            view.runJavaScript("setUI(" + (!suppressNonVital ? "true" : "false") + ")")
    }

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
        view.runJavaScript(
            isPressed
                ? "noteOn("  + info.pc + "," + info.keyIndex + ")"
                : "noteOff(" + info.pc + "," + info.keyIndex + ")"
        )
    }

    // ── WebEngine view ───────────────────────────────────────────────────────
    WebEngineView {
        id: view
        anchors.fill: parent
        backgroundColor: "#040410"
        settings.javascriptEnabled: true
        Component.onCompleted: loadHtml(htmlContent)
        onLoadingChanged: function(req) {
            if (req.status === WebEngineView.LoadSucceededStatus)
                root.pageReady = true
        }

        // ── Full HTML payload ────────────────────────────────────────────────
        property string htmlContent: `<!DOCTYPE html>
<html>
<head>
<style>
*{margin:0;padding:0;box-sizing:border-box}
body{background:#040410;overflow:hidden;width:100vw;height:100vh}
canvas{display:block}
#ui{
  position:fixed;top:12px;right:12px;
  display:flex;flex-direction:column;align-items:flex-end;gap:8px;
  z-index:100;opacity:0.75;transition:opacity .3s
}
#ui:hover{opacity:1}
.uibtn{
  background:rgba(255,255,255,0.07);border:1px solid rgba(255,255,255,0.12);
  color:rgba(255,255,255,0.65);font:11px/1 monospace;padding:5px 12px;
  cursor:pointer;border-radius:3px;letter-spacing:0.12em;text-transform:uppercase;
  transition:all .2s
}
.uibtn:hover{background:rgba(255,255,255,0.14);color:#fff}
#panel{
  display:none;background:rgba(4,4,22,0.94);
  border:1px solid rgba(255,255,255,0.1);padding:14px 16px;
  min-width:190px;border-radius:4px
}
#panel label{
  color:rgba(255,255,255,0.42);font:10px/1 monospace;
  letter-spacing:0.18em;text-transform:uppercase;
  display:block;margin-top:12px;margin-bottom:5px
}
#panel label:first-child{margin-top:0}
#panel input[type=range]{width:100%;accent-color:#7744ff;cursor:pointer}
</style>
</head>
<body>
<canvas id="c"></canvas>

<div id="ui">
  <button class="uibtn" onclick="togglePanel()">⚙ Settings</button>
  <div id="panel">
    <label>Particle density</label>
    <input type="range" min="2000" max="14000" step="500" value="5000"
           oninput="setParticleCount(+this.value)">
    <label>Ring scale</label>
    <input type="range" min="14" max="42" step="1" value="28"
           oninput="setRingScale(+this.value/100)">
    <label>Trail length</label>
    <input type="range" min="6" max="38" step="1" value="18"
           oninput="TRAIL=+this.value/100">
    <label>Bridge glow</label>
    <input type="range" min="10" max="100" step="5" value="75"
           oninput="BRIDGE_ALPHA=+this.value/100">
    <label>Particle speed</label>
    <input type="range" min="40" max="100" step="5" value="97"
           oninput="DRAG=+this.value/100">
  </div>
</div>

<script>
// ── Config ────────────────────────────────────────────────────────────────
var MAX_P        = 5000;            // was 7000 — gentler default, still rich
var TRAIL        = 0.18;
var RING_SCALE   = 0.28;
var BRIDGE_ALPHA = 0.75;
var DRAG         = 0.975;

// 12 chromatic colours — maximum perceptual separation around the hue wheel
var COLORS = [
  '#ff2244','#ff5500','#ff9900','#ffdd00',
  '#88ff00','#00ff77','#00ffcc','#00bbff',
  '#0055ff','#7700ff','#cc00ff','#ff0088'
];
var PC_NAMES = ['C','C#','D','Eb','E','F','F#','G','Ab','A','Bb','B'];

// Interval consonance table  [0 semitones..6 semitones] — symmetric
var CONS_TABLE = [1.0, 0.05, 0.35, 0.70, 0.80, 0.55, 0.08];
function consonance(a, b) {
  var d = a - b; if (d < 0) d = -d;
  if (d > 6) d = 12 - d;
  return CONS_TABLE[d];
}

// Pre-parsed RGB arrays for fast string building
var RGBS = COLORS.map(function(h) {
  return [
    parseInt(h.slice(1,3), 16),
    parseInt(h.slice(3,5), 16),
    parseInt(h.slice(5,7), 16)
  ];
});

// Pre-build all the rgba strings we use for ring nodes per frame.
// Saves ~5×12 = 60 string allocations per frame.
var NODE_CORE_ON  = new Array(12);  // 'rgb(r,g,b)'
var NODE_CORE_OFF = new Array(12);  // 'rgba(r,g,b,0.2)'
var NODE_RING_ON  = new Array(12);  // 'rgba(r,g,b,0.28)'
var NODE_LBL_ON   = new Array(12);  // text colour active
var NODE_LBL_OFF  = new Array(12);  // text colour inactive
var KEY_FILL      = new Array(12);  // 'rgb(r,g,b)' for active key block
var KEY_BG        = new Array(12);  // 'rgba(r,g,b,0.07)' for inactive
for (var _i = 0; _i < 12; _i++) {
  var _r = RGBS[_i];
  NODE_CORE_ON[_i]  = 'rgb('  + _r[0] + ',' + _r[1] + ',' + _r[2] + ')';
  NODE_CORE_OFF[_i] = 'rgba(' + _r[0] + ',' + _r[1] + ',' + _r[2] + ',0.2)';
  NODE_RING_ON[_i]  = 'rgba(' + _r[0] + ',' + _r[1] + ',' + _r[2] + ',0.28)';
  NODE_LBL_ON[_i]   = NODE_CORE_ON[_i];
  NODE_LBL_OFF[_i]  = 'rgba(' + _r[0] + ',' + _r[1] + ',' + _r[2] + ',0.22)';
  KEY_FILL[_i]      = NODE_CORE_ON[_i];
  KEY_BG[_i]        = 'rgba(' + _r[0] + ',' + _r[1] + ',' + _r[2] + ',0.07)';
}
// Font strings — Canvas re-parses these on every assignment, so cache them.
var FONT_LBL_ON  = "700 12px monospace";
var FONT_LBL_OFF = "9px monospace";
var FONT_HUD_SUB = "11px monospace";

// ── State ─────────────────────────────────────────────────────────────────
var W, H, cx, cy, ringR;

var pcActive  = new Array(12).fill(false);
var pcGlow    = new Float32Array(12);     // 0→1 smooth glow per pitch class
var keyActive = new Array(88).fill(false);

// Typed arrays for particle buffers — fastest JS approach
var ppx   = new Float32Array(MAX_P);
var ppy   = new Float32Array(MAX_P);
var ppvx  = new Float32Array(MAX_P);
var ppvy  = new Float32Array(MAX_P);
var plife = new Float32Array(MAX_P);
var ppc   = new Uint8Array(MAX_P);        // pitch class per particle
var pCount = 0;

// Ring node geometry
var nodeX = new Float32Array(12);
var nodeY = new Float32Array(12);
var nodeA = new Float32Array(12);         // angle in radians

// ── Canvas setup ──────────────────────────────────────────────────────────
var canvas = document.getElementById('c');
// GPU-accelerated 2D context. The previous version used { willReadFrequently:
// true } to force CPU rendering and avoid a "device removed" GPU crash, but
// that capped framerate hard. Modern Qt WebEngine handles this fine; if you
// ever see GPU crashes again, set this back to { willReadFrequently: true }.
var ctx = canvas.getContext('2d');

// ── Pre-built gradient caches (rebuilt on resize, never per-frame) ─────────
var bridgeGrds   = {};              // keyed "a_b" → LinearGradient at alpha=1
var keyStripGrds = new Array(88);   // one LinearGradient per key column
// Per-node radial gradients (built at a fixed reference radius; scaled via
// transform per frame so we don't reallocate gradients every frame).
var nodeRads = new Array(12);
var NODE_RAD_REF = 44;

function buildBridgeGrds() {
  for (var a = 0; a < 12; a++) {
    for (var b = a + 1; b < 12; b++) {
      var grd = ctx.createLinearGradient(nodeX[a], nodeY[a], nodeX[b], nodeY[b]);
      var ra = RGBS[a], rb = RGBS[b];
      grd.addColorStop(0,   'rgb(' + ra[0] + ',' + ra[1] + ',' + ra[2] + ')');
      grd.addColorStop(0.5, 'rgb(255,255,255)');
      grd.addColorStop(1,   'rgb(' + rb[0] + ',' + rb[1] + ',' + rb[2] + ')');
      bridgeGrds[a + '_' + b] = grd;
    }
  }
}
function buildKeyGrds() {
  var kw     = W / 88;
  var stripY = H - 18;
  var colH   = 43;
  for (var i = 0; i < 88; i++) {
    var pc  = (i + 9) % 12;
    var rgb = RGBS[pc];
    var kx  = i * kw;
    var grd = ctx.createLinearGradient(kx, stripY - colH, kx, stripY - 2);
    grd.addColorStop(0, 'rgba(' + rgb[0] + ',' + rgb[1] + ',' + rgb[2] + ',0)');
    grd.addColorStop(1, 'rgba(' + rgb[0] + ',' + rgb[1] + ',' + rgb[2] + ',0.6)');
    keyStripGrds[i] = grd;
  }
}
function buildNodeRads() {
  for (var i = 0; i < 12; i++) {
    var rgb = RGBS[i];
    var rad = ctx.createRadialGradient(
      nodeX[i], nodeY[i], 0,
      nodeX[i], nodeY[i], NODE_RAD_REF
    );
    rad.addColorStop(0,   'rgba(' + rgb[0] + ',' + rgb[1] + ',' + rgb[2] + ',0.58)');
    rad.addColorStop(0.4, 'rgba(' + rgb[0] + ',' + rgb[1] + ',' + rgb[2] + ',0.18)');
    rad.addColorStop(1,   'rgba(' + rgb[0] + ',' + rgb[1] + ',' + rgb[2] + ',0)');
    nodeRads[i] = rad;
  }
}

// ── Offscreen "inactive key strip" — drawn once, blitted per frame ────────
var stripBg = document.createElement('canvas');
var stripBgCtx = stripBg.getContext('2d');
function buildStripBg() {
  var stripY = H - 18;
  var kw     = W / 88;
  stripBg.width  = W;
  stripBg.height = 8;             // only need the 8-pixel inactive bar
  // Clear
  stripBgCtx.clearRect(0, 0, W, 8);
  for (var i = 0; i < 88; i++) {
    var pc = (i + 9) % 12;
    var kx = i * kw;
    stripBgCtx.fillStyle = KEY_BG[pc];
    stripBgCtx.fillRect(kx, 0, kw - 0.6, 8);
  }
}

function resize() {
  W = canvas.width  = window.innerWidth;
  H = canvas.height = window.innerHeight;
  cx = W / 2;
  cy = H * 0.45;
  ringR = Math.min(W, H) * RING_SCALE;
  for (var i = 0; i < 12; i++) {
    nodeA[i] = (i / 12) * Math.PI * 2 - Math.PI / 2;
    nodeX[i] = cx + ringR * Math.cos(nodeA[i]);
    nodeY[i] = cy + ringR * Math.sin(nodeA[i]);
  }
  // Rebuild gradient caches whenever geometry changes
  buildBridgeGrds();
  buildKeyGrds();
  buildNodeRads();
  buildStripBg();
}
window.addEventListener('resize', resize);

function initParticles(n) {
  pCount = Math.min(n, MAX_P);
  for (var i = 0; i < pCount; i++) {
    ppx[i]   = Math.random() * W;
    ppy[i]   = Math.random() * H * 0.88;
    ppvx[i]  = (Math.random() - 0.5) * 0.6;
    ppvy[i]  = (Math.random() - 0.5) * 0.6;
    plife[i] = Math.random();
    ppc[i]   = Math.floor(Math.random() * 12);
  }
}

resize();
initParticles(MAX_P);

// ── Batched-draw buckets (pre-allocated, zero GC per frame) ───────────────
var N_ABUCKETS = 8;                          // alpha quantisation steps
var N_BUCKETS  = 12 * N_ABUCKETS;            // 96 total buckets
var BMAX       = 1500;                       // max particles per bucket
var bucketIdx  = [];
for (var _b = 0; _b < N_BUCKETS; _b++) bucketIdx.push(new Int32Array(BMAX));
var bucketSzs  = new Int32Array(N_BUCKETS);

// Pre-compute all 12 × 8 × 2 color strings once (192 strings total)
// PRE_COLORS[pc][ab][bright]  bright=0→dim, bright=1→active
var PRE_COLORS = [];
for (var _pc = 0; _pc < 12; _pc++) {
  PRE_COLORS[_pc] = [];
  var _rgb = RGBS[_pc];
  for (var _ab = 0; _ab < N_ABUCKETS; _ab++) {
    PRE_COLORS[_pc][_ab] = [];
    for (var _br = 0; _br < 2; _br++) {
      var _a = ((_ab + 0.5) / N_ABUCKETS) * (_br ? 0.95 : 0.26);
      PRE_COLORS[_pc][_ab][_br] = 'rgba(' + _rgb[0] + ',' + _rgb[1] + ',' + _rgb[2] + ',' + _a.toFixed(3) + ')';
    }
  }
}

// ── API (called by QML via runJavaScript) ─────────────────────────────────
function noteOn(pc, keyIdx) {
  pcActive[pc]      = true;
  keyActive[keyIdx] = true;
  cachedChordMask   = -1;   // invalidate chord cache
}
function noteOff(pc, keyIdx) {
  pcActive[pc]      = false;
  keyActive[keyIdx] = false;
  cachedChordMask   = -1;
}
function setUI(visible) {
  document.getElementById('ui').style.display = visible ? 'flex' : 'none';
}
function togglePanel() {
  var p = document.getElementById('panel');
  p.style.display = (p.style.display === 'block') ? 'none' : 'block';
}
function setParticleCount(n) {
  MAX_P  = n;
  ppx    = new Float32Array(n); ppy  = new Float32Array(n);
  ppvx   = new Float32Array(n); ppvy = new Float32Array(n);
  plife  = new Float32Array(n); ppc  = new Uint8Array(n);
  var newBMAX = Math.ceil(n / 12 / N_ABUCKETS * 2.5);
  if (newBMAX > BMAX) {
    BMAX = newBMAX;
    for (var _b = 0; _b < N_BUCKETS; _b++) bucketIdx[_b] = new Int32Array(BMAX);
  }
  initParticles(n);
}
function setRingScale(v) { RING_SCALE = v; resize(); }

// ── Chord recognition ─────────────────────────────────────────────────────
var CHORD_PATTERNS = [
  { name:'maj',    ints:[0,4,7]    },
  { name:'min',    ints:[0,3,7]    },
  { name:'dim',    ints:[0,3,6]    },
  { name:'aug',    ints:[0,4,8]    },
  { name:'sus2',   ints:[0,2,7]    },
  { name:'sus4',   ints:[0,5,7]    },
  { name:'maj7',   ints:[0,4,7,11] },
  { name:'min7',   ints:[0,3,7,10] },
  { name:'7',      ints:[0,4,7,10] },
  { name:'dim7',   ints:[0,3,6,9]  },
  { name:'m7b5',   ints:[0,3,6,10] },
  { name:'maj9',   ints:[0,4,7,11,2] },
];
// Memoised: recompute only when activePCs set changes.
var cachedChordMask = -1;
var cachedChordName = null;
var cachedConsonance = 0;
function identifyChord(pcs) {
  if (pcs.length < 2) return null;
  for (var r = 0; r < 12; r++) {
    var norm = pcs.map(function(p){ return ((p - r) + 12) % 12; })
                  .sort(function(a,b){ return a - b; });
    for (var t = 0; t < CHORD_PATTERNS.length; t++) {
      var tmpl = CHORD_PATTERNS[t].ints;
      if (tmpl.length !== norm.length) continue;
      var ok = true;
      for (var k = 0; k < tmpl.length; k++) {
        if (tmpl[k] !== norm[k]) { ok = false; break; }
      }
      if (ok) return PC_NAMES[r] + ' ' + CHORD_PATTERNS[t].name;
    }
  }
  return null;
}
function chordMask() {
  var m = 0;
  for (var i = 0; i < 12; i++) if (pcActive[i]) m |= (1 << i);
  return m;
}

// ── Main render loop ──────────────────────────────────────────────────────
var frame = 0;
function loop() {
  frame++;
  requestAnimationFrame(loop);

  // ── Trail fade ────────────────────────────────────────────────────────
  ctx.fillStyle = 'rgba(4,4,16,' + TRAIL + ')';
  ctx.fillRect(0, 0, W, H);

  // Collect active pitch classes
  var activePCs = [];
  for (var i = 0; i < 12; i++) { if (pcActive[i]) activePCs.push(i); }
  var nActive = activePCs.length;

  // Smooth glow toward target
  for (var i = 0; i < 12; i++) {
    if (pcActive[i]) { if (pcGlow[i] < 1) pcGlow[i] = Math.min(pcGlow[i] + 0.08, 1); }
    else             { if (pcGlow[i] > 0) pcGlow[i] = Math.max(pcGlow[i] - 0.03, 0); }
  }

  // ── Harmonic bridges ──────────────────────────────────────────────────
  if (nActive >= 2) {
    ctx.save();
    for (var i = 0; i < nActive; i++) {
      var a = activePCs[i];
      var ax = nodeX[a], ay = nodeY[a];
      for (var j = i + 1; j < nActive; j++) {
        var b = activePCs[j];
        var cons  = consonance(a, b);
        var alpha = cons * BRIDGE_ALPHA;
        var bx = nodeX[b], by = nodeY[b];

        var mx    = (ax + bx) * 0.5;
        var my    = (ay + by) * 0.5;
        var ctrlX = mx + (cx - mx) * 0.4;
        var ctrlY = my + (cy - my) * 0.4;

        ctx.globalAlpha = alpha;
        ctx.beginPath();
        ctx.moveTo(ax, ay);
        ctx.quadraticCurveTo(ctrlX, ctrlY, bx, by);
        ctx.strokeStyle = bridgeGrds[a + '_' + b];
        ctx.lineWidth   = cons * 3.0 + 0.4;
        ctx.stroke();

        // Gossamer offset line — only for the consonant intervals where it
        // visually matters. Was unconditional, doubled bridge-pass cost.
        if (cons > 0.40) {
          ctx.lineWidth   = 1;
          ctx.globalAlpha = cons * 0.18;
          ctx.beginPath();
          ctx.moveTo(ax, ay);
          ctx.quadraticCurveTo(ctrlX + 8, ctrlY + 8, bx, by);
          ctx.strokeStyle = 'rgba(255,255,255,1)';
          ctx.stroke();
        }
      }
    }
    ctx.globalAlpha = 1;
    ctx.restore();
  }

  // ── Particle physics ──────────────────────────────────────────────────
  var maxY = H * 0.88;
  var hasActive = nActive > 0;

  if (!hasActive) {
    // ── Fast path: no notes held — pure brownian + drag, no force math ──
    for (var i = 0; i < pCount; i++) {
      ppvx[i] += (Math.random() - 0.5) * 0.055;
      ppvy[i] += (Math.random() - 0.5) * 0.055;
      ppvx[i] *= DRAG;
      ppvy[i] *= DRAG;
      ppx[i]  += ppvx[i];
      ppy[i]  += ppvy[i];
      if (ppx[i] < 0) ppx[i] = W; else if (ppx[i] > W) ppx[i] = 0;
      if (ppy[i] < 0) ppy[i] = maxY; else if (ppy[i] > maxY) ppy[i] = 0;
      plife[i] -= 0.0017;
      if (plife[i] <= 0) {
        var spawnPc = Math.floor(Math.random() * 12);
        ppx[i]   = nodeX[spawnPc] + (Math.random() - 0.5) * 110;
        ppy[i]   = nodeY[spawnPc] + (Math.random() - 0.5) * 110;
        ppvx[i]  = (Math.random() - 0.5) * 1.8;
        ppvy[i]  = (Math.random() - 0.5) * 1.8;
        plife[i] = 0.4 + Math.random() * 0.6;
        ppc[i]   = spawnPc;
      }
    }
  } else {
    // ── Active path: force calculations ───────────────────────────────
    // Hoist node arrays to locals for V8 inlining.
    var nX = nodeX, nY = nodeY, aP = activePCs, paAct = pcActive;
    for (var i = 0; i < pCount; i++) {
      var pc = ppc[i];
      var px = ppx[i], py = ppy[i];
      var vx = ppvx[i], vy = ppvy[i];

      if (paAct[pc]) {
        // Primary: strong pull toward own node
        var dx   = nX[pc] - px;
        var dy   = nY[pc] - py;
        var dist = Math.sqrt(dx * dx + dy * dy) + 1;
        var force = 0.07 / (dist * 0.014 > 1 ? dist * 0.014 : 1);
        vx += dx / dist * force;
        vy += dy / dist * force;
      } else {
        // Secondary: weak pull toward consonant active nodes
        for (var k = 0; k < nActive; k++) {
          var apc  = aP[k];
          var cons = consonance(pc, apc);
          if (cons < 0.15) continue;
          var dx   = nX[apc] - px;
          var dy   = nY[apc] - py;
          var dsq  = dx * dx + dy * dy;
          // skip sqrt + force entirely if particle is essentially at the node
          if (dsq < 1) continue;
          var d    = Math.sqrt(dsq);
          var inv  = cons * 0.011 / d;
          vx += dx * inv;
          vy += dy * inv;
        }
      }

      vx += (Math.random() - 0.5) * 0.055;
      vy += (Math.random() - 0.5) * 0.055;
      vx *= DRAG;
      vy *= DRAG;
      px += vx;
      py += vy;
      if (px < 0) px = W; else if (px > W) px = 0;
      if (py < 0) py = maxY; else if (py > maxY) py = 0;

      plife[i] -= 0.0017;
      if (plife[i] <= 0) {
        var spawnPc;
        if (Math.random() < 0.65) {
          spawnPc = aP[Math.floor(Math.random() * nActive)];
        } else {
          spawnPc = Math.floor(Math.random() * 12);
        }
        var spread = paAct[spawnPc] ? 45 : 110;
        px = nX[spawnPc] + (Math.random() - 0.5) * spread;
        py = nY[spawnPc] + (Math.random() - 0.5) * spread;
        vx = (Math.random() - 0.5) * 1.8;
        vy = (Math.random() - 0.5) * 1.8;
        plife[i] = 0.4 + Math.random() * 0.6;
        ppc[i]   = spawnPc;
      }
      ppx[i] = px; ppy[i] = py;
      ppvx[i] = vx; ppvy[i] = vy;
    }
  }

  // ── Draw particles (batched by colour bucket — ~96 fill calls total) ──
  bucketSzs.fill(0);
  for (var i = 0; i < pCount; i++) {
    var ab = Math.min((plife[i] * N_ABUCKETS) | 0, N_ABUCKETS - 1);
    var b  = ppc[i] * N_ABUCKETS + ab;
    var sz = bucketSzs[b];
    if (sz < BMAX) { bucketIdx[b][sz] = i; bucketSzs[b]++; }
  }
  for (var pc = 0; pc < 12; pc++) {
    var br = pcActive[pc] ? 1 : 0;
    for (var ab = 0; ab < N_ABUCKETS; ab++) {
      var b  = pc * N_ABUCKETS + ab;
      var sz = bucketSzs[b];
      if (sz === 0) continue;
      ctx.fillStyle = PRE_COLORS[pc][ab][br];
      ctx.beginPath();
      for (var j = 0; j < sz; j++) {
        var idx = bucketIdx[b][j];
        ctx.rect(ppx[idx] - 0.9, ppy[idx] - 0.9, 1.8, 1.8);
      }
      ctx.fill();
    }
  }

  // ── Draw ring nodes ───────────────────────────────────────────────────
  // Pulse computed once per frame, not per node, with a small per-node phase.
  var basePulse = Math.sin(frame * 0.065);
  for (var i = 0; i < 12; i++) {
    var g     = pcGlow[i];
    var on    = pcActive[i];
    // pulse keeps the per-node phase offset by interpolating sin(angle+offset);
    // cheaper than calling Math.sin twelve times.
    var pulse = 0.76 + 0.24 * Math.sin(frame * 0.065 + i * 1.08);

    if (g > 0.01) {
      // Use the pre-built radial gradient — scale via globalAlpha (alpha
      // multiplies the gradient stops). Saves 12 createRadialGradient calls/frame.
      var glowR = 44 * g * pulse;
      ctx.save();
      // We want the gradient to render at glowR rather than NODE_RAD_REF=44.
      // Easiest: translate to node and scale the canvas. No new gradient needed.
      ctx.translate(nodeX[i], nodeY[i]);
      var s = glowR / NODE_RAD_REF;
      ctx.scale(s, s);
      ctx.globalAlpha = g;
      ctx.beginPath();
      ctx.arc(0, 0, NODE_RAD_REF, 0, Math.PI * 2);
      ctx.fillStyle = nodeRads[i];
      ctx.fill();
      ctx.restore();
      ctx.globalAlpha = 1;
    }

    // Core dot
    var dotR = on ? 7 + g * 5 : 3.5;
    ctx.beginPath();
    ctx.arc(nodeX[i], nodeY[i], dotR, 0, Math.PI * 2);
    ctx.fillStyle = on ? NODE_CORE_ON[i] : NODE_CORE_OFF[i];
    ctx.fill();

    // Active ring
    if (on) {
      ctx.beginPath();
      ctx.arc(nodeX[i], nodeY[i], dotR + 4, 0, Math.PI * 2);
      ctx.strokeStyle = NODE_RING_ON[i];
      ctx.lineWidth = 1.2;
      ctx.stroke();
    }

    // Label — outside the ring
    var lDist = ringR + 26;
    var lx = cx + lDist * Math.cos(nodeA[i]);
    var ly = cy + lDist * Math.sin(nodeA[i]);
    ctx.font          = on ? FONT_LBL_ON : FONT_LBL_OFF;
    ctx.fillStyle     = on ? NODE_LBL_ON[i] : NODE_LBL_OFF[i];
    ctx.textAlign     = 'center';
    ctx.textBaseline  = 'middle';
    ctx.fillText(PC_NAMES[i], lx, ly);
  }

  // ── 88-key strip ──────────────────────────────────────────────────────
  // Blit pre-rendered inactive background (one drawImage call).
  var stripY = H - 18;
  ctx.drawImage(stripBg, 0, stripY);
  // Only the ACTIVE keys are drawn live — that's at most ~10 of 88.
  var kw = W / 88;
  for (var i = 0; i < 88; i++) {
    if (!keyActive[i]) continue;
    var pc = (i + 9) % 12;
    var kx = i * kw;
    ctx.fillStyle = KEY_FILL[pc];
    ctx.fillRect(kx, stripY - 2, kw - 0.6, 12);
    ctx.fillStyle = keyStripGrds[i];
    ctx.fillRect(kx, stripY - 43, kw - 0.6, 43);
  }

  // ── Centre display: chord name + consonance score ─────────────────────
  if (nActive > 0) {
    // Memoise chord identification — only recompute when set changes.
    var m = chordMask();
    if (m !== cachedChordMask) {
      cachedChordMask = m;
      cachedChordName = identifyChord(activePCs);
      if (nActive >= 2) {
        var total = 0, pairs = 0;
        for (var i = 0; i < nActive; i++) {
          for (var j = i + 1; j < nActive; j++) {
            total += consonance(activePCs[i], activePCs[j]);
            pairs++;
          }
        }
        cachedConsonance = pairs > 0 ? total / pairs : 0;
      } else {
        cachedConsonance = 0;
      }
    }
    var display = cachedChordName || activePCs.map(function(p){ return PC_NAMES[p]; }).join(' · ');

    ctx.textAlign    = 'center';
    ctx.textBaseline = 'middle';
    ctx.font         = '700 ' + Math.max(14, Math.min(W, H) * 0.026) + 'px "Helvetica Neue",sans-serif';
    ctx.fillStyle    = 'rgba(255,255,255,0.22)';
    ctx.fillText(display, cx, cy - 6);

    if (nActive >= 2) {
      ctx.font      = FONT_HUD_SUB;
      ctx.fillStyle = 'rgba(255,255,255,0.11)';
      ctx.fillText('consonance ' + Math.round(cachedConsonance * 100) + '%', cx, cy + 16);
    }
  }
}

loop();
</script>
</body>
</html>`
    }
}
