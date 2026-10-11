import QtQuick 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: root
    pluginName: "MandelChaosObservatory"

    // ── Core properties ──────────────────────────────────────────────────────
    property real camX: 0.0
    property real camY: 0.0
    // camZ pushed back from 2.8 → 4.5 so the camera sits OUTSIDE the structure
    // even when `power` morphs it large. Was getting stuck inside the geometry.
    property real camZ: 4.5
    // Smooth glide when the user scrolls — 180 ms easing feels like a real
    // camera dolly, not a snap.
    Behavior on camZ { NumberAnimation { duration: 180; easing.type: Easing.OutQuad } }
    property real power:    8.0
    property real powerVel: 0.0
    property real time:     0.0
    NumberAnimation on time { from:0; to:1000000; duration:1000000000; loops:Animation.Infinite }

    property real colourMode: 0.0
    property real shapeMode:  0.0
    property bool settingsOpen: false

    property real axisX: 0.0
    property real axisY: 1.0
    property real axisZ: 0.0
    property real spinAngle: 0.0
    property real spinSpeed: 0.0

    // User-controlled relative rotation speed. 0 = frozen, 0.5 = default
    // (matches the existing tuned feel — multiplier = 1.0), 1.0 = ultra fast
    // (multiplier = 2.0). Applied to the spin-angle integration AND the idle
    // drift, so 0 freezes everything.
    property real rotationSpeedMul: 0.5

    // ── 88-note state ─────────────────────────────────────────────────────────
    // noteActive88 and noteHitRate88 are indexed 0-87 (A0=0 .. C8=87)
    property var noteActive88:  new Array(88).fill(false)
    property var noteHitRate88: new Array(88).fill(0.0)

    // ── Note name → index (A0=0, Bb0=1, B0=2, C1=3 ... C8=87) ───────────────
    function noteNameToIndex(name) {
        var noteMap = {
            'C':0,'C#':1,'Db':1,'D':2,'D#':3,'Eb':3,
            'E':4,'F':5,'F#':6,'Gb':6,'G':7,'G#':8,
            'Ab':8,'A':9,'A#':10,'Bb':10,'B':11
        }
        // Parse note name: e.g. "C#4", "Bb3", "A0"
        var match = name.match(/^([A-G][#b]?)(\d+)$/)
        if (!match) return -1
        var pitch = match[1], octave = parseInt(match[2])
        var semitone = noteMap[pitch]
        if (semitone === undefined) return -1
        // A0 = index 0: formula = (octave+1)*12 + semitone - 9
        var idx = (octave + 1) * 12 + semitone - 9
        return Math.max(0, Math.min(87, idx))
    }

    // ── Plugin interface: called by piano system for every note event ──────────
    function onNoteEvent(note, isPressed) {
        var idx = noteNameToIndex(note)
        if (idx < 0) return

        var arr = root.noteActive88.slice()
        arr[idx] = isPressed
        root.noteActive88 = arr

        if (isPressed) {
            var rates = root.noteHitRate88.slice()
            rates[idx] = Math.min(rates[idx] + 1.0, 20.0)
            root.noteHitRate88 = rates
        }

        // Redraw both textures whenever state changes
        colourCanvas.requestPaint()
        activeCanvas.requestPaint()
    }

    // ── 88-colour palette: hue cycles per octave, brightness rises with register
    function noteIndexToColor(idx) {
        // Same note class (C, C#, D...) shares hue family across octaves
        var hue = (idx % 12) / 12.0
        var brightness = 0.55 + (idx / 87.0) * 0.45
        var saturation = 0.85
        // HSV → RGB
        var h = hue * 6.0
        var i = Math.floor(h)
        var f = h - i
        var p = brightness * (1 - saturation)
        var q = brightness * (1 - saturation * f)
        var t2 = brightness * (1 - saturation * (1 - f))
        var r, g, b
        switch(i % 6) {
            case 0: r=brightness; g=t2; b=p; break
            case 1: r=q; g=brightness; b=p; break
            case 2: r=p; g=brightness; b=t2; break
            case 3: r=p; g=q; b=brightness; break
            case 4: r=t2; g=p; b=brightness; break
            default: r=brightness; g=p; b=q; break
        }
        return Qt.rgba(r, g, b, 1.0)
    }

    // ── Hidden 88×1 Canvas — note colours texture ─────────────────────────────
    Canvas {
        id: colourCanvas
        width: 88; height: 1
        visible: false
        onPaint: {
            var ctx = getContext("2d")
            for (var i = 0; i < 88; i++) {
                ctx.fillStyle = root.noteIndexToColor(i)
                ctx.fillRect(i, 0, 1, 1)
            }
        }
        Component.onCompleted: requestPaint()
    }

    // ── Hidden 88×1 Canvas — note active texture ──────────────────────────────
    Canvas {
        id: activeCanvas
        width: 88; height: 1
        visible: false
        onPaint: {
            var ctx = getContext("2d")
            for (var i = 0; i < 88; i++) {
                var v = root.noteActive88[i] ? 1.0 : 0.0
                ctx.fillStyle = Qt.rgba(v, v, v, 1.0)
                ctx.fillRect(i, 0, 1, 1)
            }
        }
        Component.onCompleted: requestPaint()
    }

    // ── Rotation matrix ───────────────────────────────────────────────────────
    function makeRotMatrix(ax, ay, az, angle) {
        var c=Math.cos(angle), s=Math.sin(angle), t=1.0-c
        var len=Math.sqrt(ax*ax+ay*ay+az*az)
        if(len<0.0001){ax=0;ay=1;az=0}else{ax/=len;ay/=len;az/=len}
        return [t*ax*ax+c,t*ax*ay-s*az,t*ax*az+s*ay,
                t*ax*ay+s*az,t*ay*ay+c,t*ay*az-s*ax,
                t*ax*az-s*ay,t*ay*az+s*ax,t*az*az+c]
    }
    property var rotMat: [1,0,0,0,1,0,0,0,1]

    // ── Smoothing helpers (frame-rate INDEPENDENT) ───────────────────────────
    // Half-life is in seconds. dt in seconds. Returns the new value.
    // Translation: "after `halfLife` seconds, value is halfway to target."
    // This is the right way to do exponential smoothing — constant feel regardless
    // of tick rate. Doubling the timer rate WILL NOT change how snappy it feels.
    function smoothTo(current, target, halfLife, dt) {
        if (halfLife <= 0) return target
        var alpha = 1.0 - Math.pow(0.5, dt / halfLife)
        return current + (target - current) * alpha
    }

    // Smoothed velocity for the spinSpeed (was directly assigned → felt instant)
    property real spinSpeedTarget: 0.0

    // ── Physics tick: 60 Hz, all constants are dt-aware (PER-SECOND units) ──
    //
    // Translation table from the ORIGINAL per-8ms-tick constants → per-second
    // equivalents (so you can sanity-check):
    //   force coeff   0.0008 per tick  →   0.10  / sec
    //   vel damp      *0.78 per tick   →   half-life 22 ms  (very aggressive)
    //   vel cap       ±0.18 per tick   →   ±22.5 / sec
    //   idle damp     *0.55 per tick   →   half-life  9 ms
    //   idle pull     0.0005 per tick  →   0.0625 / sec  toward 8.0
    //   hit decay     *0.92 per tick   →   half-life 67 ms
    //   axis smooth   0.05 per tick    →   half-life 108 ms
    //   spin angle    +speed per tick  →   speed × 125 rad/sec
    //   idle drift    0.005 per tick   →   0.625 rad/sec
    //
    // Now SMOOTHED for musical feel (longer half-lives, gentler damping):
    Timer {
        interval: 16; repeat: true; running: true
        property real lastTick: 0
        onTriggered: {
            var now = Date.now() * 0.001
            // dt capped at 50 ms — if the GPU stutters (e.g. mandelbox at high
            // resolution) we DON'T let the physics integrate a huge jump and
            // produce visible snap. Better to fall slightly behind than catch up.
            var dt  = lastTick > 0 ? Math.min(now - lastTick, 0.05) : 0.016
            lastTick = now

            // ── POWER physics ────────────────────────────────────────────
            var anyNoteHeld = false
            for(var k=0; k<88; k++){
                if(root.noteActive88[k]){anyNoteHeld=true; break}
            }
            if(anyNoteHeld){
                // Force toward note-weighted position (per-second units)
                var forcePerSec = 0.0
                for(var k2=0; k2<88; k2++){
                    var w3 = root.noteHitRate88[k2] + (root.noteActive88[k2] ? 0.15 : 0.0)
                    if(w3 > 0.01){
                        var pos = (k2/87.0)*87.0 - 43.0
                        forcePerSec += (pos - root.power) * w3 * 0.10  // 0.10/sec = original
                    }
                }
                root.powerVel += forcePerSec * dt
                // Damping: 150 ms half-life (was 22 ms — was brick-wall, now graceful)
                root.powerVel *= Math.pow(0.5, dt / 0.15)
            } else {
                // Idle: heavier damping (60 ms half-life) + gentle return to 8.0
                root.powerVel *= Math.pow(0.5, dt / 0.06)
                if(Math.abs(root.powerVel) < 0.5)
                    root.powerVel += (8.0 - root.power) * 0.0625 * dt   // per-sec
            }
            root.powerVel = Math.max(-22.5, Math.min(22.5, root.powerVel))
            root.power   += root.powerVel * dt
            root.power    = Math.max(-43.0, Math.min(44.0, root.power))

            // ── HIT-RATE decay: 500 ms half-life (was 67 ms — much smoother) ──
            var rateDecay = Math.pow(0.5, dt / 0.5)
            var newRates  = root.noteHitRate88.slice()
            var totalRate = 0.0
            for(var i=0; i<88; i++){
                newRates[i] *= rateDecay
                totalRate   += newRates[i]
            }
            root.noteHitRate88 = newRates

            // ── SPIN SPEED: slow buildup, low cap, always bounded ────────
            // Target: totalRate × 0.006  capped at 0.075
            //   → max angular velocity = 0.075 × 125 rad/sec ≈ 9.4 rad/sec
            //   → about 1.5 rotations per second at most (was 5/sec — frantic)
            // Half-life 1.2 s means a sudden burst of notes takes ~1 s to
            // visibly spin up, and the same to wind down. Feels deliberate.
            root.spinSpeedTarget = Math.min(totalRate * 0.006, 0.075)
            root.spinSpeed       = smoothTo(root.spinSpeed, root.spinSpeedTarget, 1.2, dt)

            // ── AXIS: 700 ms half-life (was 108 ms — the headline smoother) ──
            var bassW=0.0, midW=0.0, trebleW=0.0
            for(var j=0; j<88; j++){
                var rate = root.noteHitRate88[j]
                if(j<29)      bassW   += rate
                else if(j<59) midW    += rate
                else          trebleW += rate
            }
            var tot = bassW + midW + trebleW + 0.001
            root.axisX = smoothTo(root.axisX, bassW   /tot, 0.7, dt)
            root.axisY = smoothTo(root.axisY, trebleW /tot, 0.7, dt)
            root.axisZ = smoothTo(root.axisZ, midW    /tot, 0.7, dt)

            // ── SPIN ANGLE: speed × 125 rad/sec × user multiplier ─────────
            // rotationSpeedMul: 0 → frozen · 0.5 → default tuned feel · 1 → 2× fast
            var rotMul = root.rotationSpeedMul * 2.0
            root.spinAngle += root.spinSpeed * 125.0 * dt * rotMul
            if(root.spinSpeed < 0.003) root.spinAngle += 0.625 * dt * rotMul   // idle drift

            root.rotMat = root.makeRotMatrix(root.axisX, root.axisY, root.axisZ, root.spinAngle)
        }
    }

    // ── ShaderEffect ──────────────────────────────────────────────────────────
    // Per-shape render scale — heavier fractals render at lower resolution to
    // keep the framerate up. Without this, mandelbox stutters.
    //
    //   shape 0 MANDELBULB  → 2.0× (medium)
    //   shape 1 SINE        → 2.0× (light)
    //   shape 2 MANDELBOX   → 3.0× (heavy)
    //   shape 3 JULIA       → 2.5× (heavy)
    //   shape 4 BURN SHIP   → 2.5× (heavy)
    //   shape 5 COSINE      → 2.0× (light)
    //   shape 6 MENGER      → 2.0× (light — geometric, few iters)
    //   shape 7 APOLLONIAN  → 2.5× (medium — 8 IFS iters)
    //   shape 8 KLEINIAN    → 2.5× (medium — 10 IFS iters)
    property real renderScale: {
        var s = Math.round(root.shapeMode)
        if (s === 2) return 3.0                              // mandelbox
        if (s === 3 || s === 4 || s === 7 || s === 8) return 2.5  // julia, ship, apollonian, kleinian
        return 2.0
    }
    Item {
        anchors.fill: parent
        ShaderEffect {
            // Render at (1/renderScale) resolution and scale back up. With
            // `smooth: true` the bilinear upscale hides the pixel reduction.
            width:  Math.floor(root.width  / renderScale)
            height: Math.floor(root.height / renderScale)
            anchors.centerIn: parent
            scale: renderScale; transformOrigin: Item.Center
            smooth: true
            layer.enabled: false

            property real camX:   root.camX
            property real camY:   root.camY
            property real camZ:   root.camZ
            property real power:  root.power
            property real time:   root.time
            property real aspect: root.width / root.height
            property real colourMode: root.colourMode
            property real shapeMode:  root.shapeMode

            property real r00: root.rotMat[0]; property real r01: root.rotMat[1]; property real r02: root.rotMat[2]
            property real r10: root.rotMat[3]; property real r11: root.rotMat[4]; property real r12: root.rotMat[5]
            property real r20: root.rotMat[6]; property real r21: root.rotMat[7]; property real r22: root.rotMat[8]

            // The two 88×1 textures — bound at 1 and 2
            property var noteColourTex: colourCanvas
            property var noteActiveTex: activeCanvas

            fragmentShader: "mandelchaosobservatory.qsb"
        }
    }

    // ── Mouse drag and scroll ────────────────────────────────────────────────
    // Drag: spin (left/right) and axis tilt (up/down) — unchanged.
    // Scroll: ZOOM (camera moves along Z toward / away from origin).
    //   ↑ scroll = zoom IN  (camZ decreases, approaches structure)
    //   ↓ scroll = zoom OUT (camZ increases, retreats into depth)
    // Bounded so you never end up inside the geometry or floating in deep space.
    MouseArea {
        anchors.fill: parent
        property real lx:0; property real ly:0; property bool act:false
        onPressed:  (m)=>{ lx=m.x; ly=m.y; act=true }
        onReleased: { act=false }
        onPositionChanged: (m)=>{
            if(!act) return
            var dx=m.x-lx; var dy=m.y-ly; lx=m.x; ly=m.y
            root.spinAngle+=dx*0.01
            root.axisX=Math.max(-1,Math.min(1,root.axisX+dy*0.005))
        }
        onWheel: (w)=>{
            // angleDelta.y is typically ±120 per notch on a real wheel.
            // Normalise so one notch = ~0.4 units of camZ change.
            var step = -w.angleDelta.y / 300.0
            root.camZ = Math.max(1.6, Math.min(12.0, root.camZ + step))
        }
    }

    // ── Settings button ───────────────────────────────────────────────────────
    Rectangle {
        id: settingsBtn
        anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 12
        width:36; height:36; radius:18
        color: root.settingsOpen?Qt.rgba(1,1,1,0.18):Qt.rgba(1,1,1,0.07)
        border.color: Qt.rgba(1,1,1,0.15)
        Text { anchors.centerIn:parent; text:"⚙"; color:"white"; font.pixelSize:16 }
        MouseArea { anchors.fill:parent; onClicked: root.settingsOpen=!root.settingsOpen }
    }

    // ── Settings panel ────────────────────────────────────────────────────────
    Rectangle {
        anchors.top: settingsBtn.bottom; anchors.right: parent.right
        anchors.topMargin:6; anchors.rightMargin:12
        width:200; height:panelCol.height+24; radius:12
        color:Qt.rgba(0,0,0,0.82); border.color:Qt.rgba(1,1,1,0.1)
        visible: root.settingsOpen

        Column {
            id: panelCol
            anchors.top:parent.top; anchors.left:parent.left
            anchors.margins:14; spacing:12; width:parent.width-28

            Text { text:"COLOUR MODE"; color:Qt.rgba(1,1,1,0.4)
                   font.pixelSize:9; font.family:"Courier New"; font.letterSpacing:1 }
            Rectangle {
                width:parent.width; height:34; radius:8
                color:root.colourMode<0.5?"#0d2a1a":Qt.rgba(1,1,1,0.05)
                border.color:root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.1)
                Row { anchors.centerIn:parent; spacing:8
                    Text { text:"✦"; color:root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.3)
                           font.pixelSize:12; anchors.verticalCenter:parent.verticalCenter }
                    Text { text:"HIGHLIGHT"; color:root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.3)
                           font.pixelSize:11; font.family:"Courier New" } }
                MouseArea { anchors.fill:parent; onClicked:root.colourMode=0.0 }
            }
            Rectangle {
                width:parent.width; height:34; radius:8
                color:root.colourMode>0.5?"#0d2a1a":Qt.rgba(1,1,1,0.05)
                border.color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.1)
                Row { anchors.centerIn:parent; spacing:8
                    Text { text:"◆"; color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.3)
                           font.pixelSize:12; anchors.verticalCenter:parent.verticalCenter }
                    Text { text:"ONLY"; color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.3)
                           font.pixelSize:11; font.family:"Courier New" } }
                MouseArea { anchors.fill:parent; onClicked:root.colourMode=1.0 }
            }

            Text { text:"power:"+root.power.toFixed(1)+"  vel:"+root.powerVel.toFixed(2)
                   color:Qt.rgba(1,1,1,0.3); font.pixelSize:9; font.family:"Courier New" }

            // ── RELATIVE ROTATION SPEED slider ───────────────────────────
            Text { text:"RELATIVE ROTATION SPEED"
                   color:Qt.rgba(1,1,1,0.4)
                   font.pixelSize:9; font.family:"Courier New"; font.letterSpacing:1 }
            Rectangle {
                id: rotSlider
                width: parent.width; height: 22; radius: 4
                color: Qt.rgba(1,1,1,0.05); border.color: Qt.rgba(1,1,1,0.1)
                property real trackInset: 8
                property real trackWidth: width - trackInset*2
                // track background
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    x: rotSlider.trackInset
                    width: rotSlider.trackWidth; height: 3; radius: 1.5
                    color: Qt.rgba(1,1,1,0.10)
                }
                // filled portion
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    x: rotSlider.trackInset
                    width: rotSlider.trackWidth * root.rotationSpeedMul
                    height: 3; radius: 1.5
                    color: "#33ffbb"
                }
                // handle / thumb
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    x: rotSlider.trackInset + rotSlider.trackWidth * root.rotationSpeedMul - width/2
                    width: 10; height: 16; radius: 2
                    color: "#33ffbb"; border.color: "#0d2a1a"; border.width: 1
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    function setFromX(x) {
                        var v = (x - rotSlider.trackInset) / rotSlider.trackWidth
                        root.rotationSpeedMul = Math.max(0, Math.min(1, v))
                    }
                    onPressed: (m)=> setFromX(m.x)
                    onPositionChanged: (m)=> { if (pressed) setFromX(m.x) }
                }
            }
            Text {
                text: "× " + (root.rotationSpeedMul * 2.0).toFixed(2) +
                      (root.rotationSpeedMul === 0 ? "  · frozen" :
                       root.rotationSpeedMul < 0.5 ? "  · slow"   :
                       root.rotationSpeedMul > 0.5 ? "  · fast"   : "")
                color: Qt.rgba(1,1,1,0.3)
                font.pixelSize: 9; font.family: "Courier New"
            }

            Text { text:"SHAPE MODE"; color:Qt.rgba(1,1,1,0.4)
                   font.pixelSize:9; font.family:"Courier New"; font.letterSpacing:1 }
            Repeater {
                model:9
                Rectangle {
                    required property int index
                    width:panelCol.width; height:26; radius:6
                    property bool sel: Math.round(root.shapeMode)===index
                    color:sel?"#0d2a1a":Qt.rgba(1,1,1,0.04)
                    border.color:sel?"#33ffbb":Qt.rgba(1,1,1,0.08)
                    Text { anchors.centerIn:parent
                        text:["⬡ MANDELBULB","∿ SINE","⬛ MANDELBOX",
                              "◎ JULIA","⚓ BURN SHIP","◠ COSINE",
                              "▦ MENGER","○ APOLLONIAN","≈ KLEINIAN"][index]
                        color:sel?"#33ffbb":Qt.rgba(1,1,1,0.3)
                        font.pixelSize:10; font.family:"Courier New" }
                    MouseArea { anchors.fill:parent; onClicked:root.shapeMode=index }
                }
            }
        }
    }

    // ── Info ──────────────────────────────────────────────────────────────────
    Text {
        anchors.top:parent.top; anchors.left:parent.left; anchors.margins:10
        color:Qt.rgba(1,1,1,0.2); font.pixelSize:9; font.family:"Courier New"
        text:"p:"+root.power.toFixed(1)+"  v:"+root.powerVel.toFixed(2)+
             "  spd:"+root.spinSpeed.toFixed(3)
    }

    // ── Startup popup (unchanged) ─────────────────────────────────────────────
    Rectangle {
        id: popup
        anchors.centerIn:parent; width:420; height:160; radius:16
        color:Qt.rgba(0,0,0,0.92); border.color:Qt.rgba(1,1,1,0.12)
        visible:true; z:999
        Column {
            anchors.centerIn:parent; spacing:14; width:parent.width-48
            Text {
                width:parent.width
                text:"For the people using this — please try the Fractal Explorer version (as this is a mere spinning orb from outside). If it's not yet available, please someone build it. It will be sooooo much more fun."
                color:Qt.rgba(1,1,1,0.75); font.pixelSize:12; font.family:"Courier New"
                wrapMode:Text.WordWrap; horizontalAlignment:Text.AlignHCenter
            }
            Rectangle {
                anchors.horizontalCenter:parent.horizontalCenter
                width:80; height:28; radius:14
                color:okma.containsMouse?"#1a4a2a":"#0d2a1a"; border.color:"#33ffbb"
                Behavior on color { ColorAnimation { duration:80 } }
                Text { anchors.centerIn:parent; text:"OK ✓"; color:"#33ffbb"
                       font.pixelSize:11; font.family:"Courier New" }
                MouseArea { id:okma; anchors.fill:parent; hoverEnabled:true
                    onClicked:popup.visible=false }
            }
        }
    }
}
