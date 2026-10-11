import QtQuick 6.5
import QtQuick.Window 6.5

Window {
    id: root
    width: 1000
    height: 800
    visible: true
    title: "Mandelbulb"
    color: "#000000"

    property real camX: 0.0
    property real camY: 0.0
    property real camZ: 2.8

    // Power: physics model — force + velocity + friction
    // Pressing a note applies a gentle force toward that note's power position.
    // Releasing removes the force. Velocity decays (friction) so it coasts to stop.
    property real power:     8.0
    property real powerVel:  0.0   // current velocity of power change

    property real time: 0.0
    NumberAnimation on time { from:0; to:1000000; duration:1000000000; loops:Animation.Infinite }

    // Colour mode: 0 = highlight,  1 = only
    property real colourMode: 0.0
    property real shapeMode: 0.0
    property bool settingsOpen: false

    property real axisX: 0.0
    property real axisY: 1.0
    property real axisZ: 0.0
    property real spinAngle: 0.0
    property real spinSpeed: 0.0

    property var noteActive:  [false,false,false,false,false,false,false,false,false,false]
    property var noteHitRate: [0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0]

    readonly property var noteColors: [
        [1.0, 0.15, 0.15],
        [1.0, 0.55, 0.0 ],
        [0.9, 0.9,  0.0 ],
        [0.1, 0.85, 0.1 ],
        [0.0, 0.85, 0.7 ],
        [0.1, 0.45, 1.0 ],
        [0.6, 0.1,  1.0 ],
        [1.0, 0.1,  0.7 ],
        [1.0, 0.75, 0.8 ],
        [0.5, 1.0,  0.3 ],
    ]

    function makeRotMatrix(ax, ay, az, angle) {
        var c=Math.cos(angle), s=Math.sin(angle), t=1.0-c
        var len=Math.sqrt(ax*ax+ay*ay+az*az)
        if (len<0.0001){ax=0;ay=1;az=0}else{ax/=len;ay/=len;az/=len}
        return [t*ax*ax+c,t*ax*ay-s*az,t*ax*az+s*ay,
                t*ax*ay+s*az,t*ay*ay+c,t*ay*az-s*ax,
                t*ax*az-s*ay,t*ay*az+s*ax,t*az*az+c]
    }
    property var rotMat: [1,0,0,0,1,0,0,0,1]

    Timer {
        interval: 8
        repeat: true
        running: true
        onTriggered: {
            // ── Power physics ─────────────────────────────────────────────
            var anyNoteHeld = false
            for (var k=0; k<10; k++) {
                if (root.noteActive[k]) { anyNoteHeld = true; break }
            }

            if (anyNoteHeld) {
                var force = 0.0
                var totalW3 = 0.0
                for (var k2=0; k2<10; k2++) {
                    var w3 = root.noteHitRate[k2] + (root.noteActive[k2] ? 0.15 : 0.0)
                    if (w3 > 0.01) {
                        var pos = (k2/9.0)*87.0 - 43.0
                        force   += (pos - root.power) * w3 * 0.0008  // very gentle
                        totalW3 += w3
                    }
                }
                root.powerVel += force
                root.powerVel *= 0.78   // more friction = slower buildup
            } else {
                root.powerVel *= 0.55   // brake fast on release
                if (Math.abs(root.powerVel) < 0.03) {
                    root.powerVel += (8.0 - root.power) * 0.0005  // tiny home pull
                }
            }

            // Hard velocity cap — shape never moves faster than this per frame
            root.powerVel = Math.max(-0.18, Math.min(0.18, root.powerVel))
            root.power += root.powerVel
            root.power = Math.max(-43.0, Math.min(44.0, root.power))

            // ── Hit rates, spin, axis ─────────────────────────────────────
            var newRates = root.noteHitRate.slice()
            var totalRate = 0.0
            for (var i=0; i<10; i++) {
                newRates[i] *= 0.92
                totalRate   += newRates[i]
            }
            root.noteHitRate = newRates
            root.spinSpeed = Math.min(totalRate * 0.015, 0.25)

            var bassW=0.0, midW=0.0, trebleW=0.0
            for (var j=0; j<10; j++) {
                var rate = root.noteHitRate[j]
                if      (j<=2) bassW   += rate
                else if (j<=6) midW    += rate
                else           trebleW += rate
            }
            var tot = bassW+midW+trebleW+0.001
            root.axisX += (bassW/tot   - root.axisX)*0.05
            root.axisY += (trebleW/tot - root.axisY)*0.05
            root.axisZ += (midW/tot    - root.axisZ)*0.05

            root.spinAngle += root.spinSpeed
            if (root.spinSpeed < 0.003) root.spinAngle += 0.005

            root.rotMat = root.makeRotMatrix(
                root.axisX, root.axisY, root.axisZ, root.spinAngle)
        }
    }

    function pressNote(idx) {
        var arr = root.noteActive.slice(); arr[idx]=true; root.noteActive=arr
        var rates = root.noteHitRate.slice()
        rates[idx] = Math.min(rates[idx]+1.0, 20.0)
        root.noteHitRate = rates
    }
    function releaseNote(idx) {
        var arr = root.noteActive.slice(); arr[idx]=false; root.noteActive=arr
    }

    // ── Renderer ──────────────────────────────────────────────────────────────
    Item {
        anchors.fill: parent
        ShaderEffect {
            width:  Math.floor(root.width  / 2)
            height: Math.floor(root.height / 2)
            anchors.centerIn: parent
            scale: 2.0; transformOrigin: Item.Center; smooth: false; layer.enabled: false

            property real camX:  root.camX
            property real camY:  root.camY
            property real camZ:  root.camZ
            property real power: root.power
            property real time:  root.time
            property real aspect: root.width / root.height
            property real colourMode: root.colourMode
            property real shapeMode: root.shapeMode

            property real r00: root.rotMat[0]; property real r01: root.rotMat[1]; property real r02: root.rotMat[2]
            property real r10: root.rotMat[3]; property real r11: root.rotMat[4]; property real r12: root.rotMat[5]
            property real r20: root.rotMat[6]; property real r21: root.rotMat[7]; property real r22: root.rotMat[8]

            property real nc0r: root.noteColors[0][0]; property real nc0g: root.noteColors[0][1]; property real nc0b: root.noteColors[0][2]
            property real nc1r: root.noteColors[1][0]; property real nc1g: root.noteColors[1][1]; property real nc1b: root.noteColors[1][2]
            property real nc2r: root.noteColors[2][0]; property real nc2g: root.noteColors[2][1]; property real nc2b: root.noteColors[2][2]
            property real nc3r: root.noteColors[3][0]; property real nc3g: root.noteColors[3][1]; property real nc3b: root.noteColors[3][2]
            property real nc4r: root.noteColors[4][0]; property real nc4g: root.noteColors[4][1]; property real nc4b: root.noteColors[4][2]
            property real nc5r: root.noteColors[5][0]; property real nc5g: root.noteColors[5][1]; property real nc5b: root.noteColors[5][2]
            property real nc6r: root.noteColors[6][0]; property real nc6g: root.noteColors[6][1]; property real nc6b: root.noteColors[6][2]
            property real nc7r: root.noteColors[7][0]; property real nc7g: root.noteColors[7][1]; property real nc7b: root.noteColors[7][2]
            property real nc8r: root.noteColors[8][0]; property real nc8g: root.noteColors[8][1]; property real nc8b: root.noteColors[8][2]
            property real nc9r: root.noteColors[9][0]; property real nc9g: root.noteColors[9][1]; property real nc9b: root.noteColors[9][2]

            property real na0: root.noteActive[0]?1.0:0.0; property real na1: root.noteActive[1]?1.0:0.0
            property real na2: root.noteActive[2]?1.0:0.0; property real na3: root.noteActive[3]?1.0:0.0
            property real na4: root.noteActive[4]?1.0:0.0; property real na5: root.noteActive[5]?1.0:0.0
            property real na6: root.noteActive[6]?1.0:0.0; property real na7: root.noteActive[7]?1.0:0.0
            property real na8: root.noteActive[8]?1.0:0.0; property real na9: root.noteActive[9]?1.0:0.0

            fragmentShader: "mandelbulb.qsb"
        }
    }

    // ── Keyboard ──────────────────────────────────────────────────────────────
    Item {
        anchors.fill: parent; focus: true
        Keys.onPressed: (e) => {
            if (e.isAutoRepeat) return
            switch(e.key) {
                case Qt.Key_1: root.pressNote(0); break; case Qt.Key_2: root.pressNote(1); break
                case Qt.Key_3: root.pressNote(2); break; case Qt.Key_4: root.pressNote(3); break
                case Qt.Key_5: root.pressNote(4); break; case Qt.Key_6: root.pressNote(5); break
                case Qt.Key_7: root.pressNote(6); break; case Qt.Key_8: root.pressNote(7); break
                case Qt.Key_9: root.pressNote(8); break; case Qt.Key_0: root.pressNote(9); break
            }
        }
        Keys.onReleased: (e) => {
            if (e.isAutoRepeat) return
            switch(e.key) {
                case Qt.Key_1: root.releaseNote(0); break; case Qt.Key_2: root.releaseNote(1); break
                case Qt.Key_3: root.releaseNote(2); break; case Qt.Key_4: root.releaseNote(3); break
                case Qt.Key_5: root.releaseNote(4); break; case Qt.Key_6: root.releaseNote(5); break
                case Qt.Key_7: root.releaseNote(6); break; case Qt.Key_8: root.releaseNote(7); break
                case Qt.Key_9: root.releaseNote(8); break; case Qt.Key_0: root.releaseNote(9); break
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        property real lx:0; property real ly:0; property bool act:false
        onPressed:  (m) => { lx=m.x; ly=m.y; act=true }
        onReleased: { act=false }
        onPositionChanged: (m) => {
            if (!act) return
            var dx=m.x-lx; var dy=m.y-ly; lx=m.x; ly=m.y
            root.spinAngle += dx*0.01
            root.axisX = Math.max(-1, Math.min(1, root.axisX+dy*0.005))
        }
        onWheel: (w) => {
            // Scroll adds velocity rather than teleporting
            root.powerVel += (w.angleDelta.y > 0 ? 0.8 : -0.8)
        }
    }

    // ── Note buttons ──────────────────────────────────────────────────────────
    Rectangle {
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 16
        width: noteRow.width+24; height: 52; radius: 26
        color: Qt.rgba(0,0,0,0.7); border.color: Qt.rgba(1,1,1,0.06)
        Row {
            id: noteRow
            anchors.centerIn: parent; spacing: 6
            Repeater {
                model: 10
                Rectangle {
                    required property int index
                    width:40; height:40; radius:20
                    property bool pressed2: root.noteActive[index]
                    property var nc: root.noteColors[index]
                    color: pressed2 ? Qt.rgba(nc[0],nc[1],nc[2],1.0)
                                    : Qt.rgba(nc[0]*0.3,nc[1]*0.3,nc[2]*0.3,0.8)
                    border.color: Qt.rgba(nc[0],nc[1],nc[2],pressed2?1.0:0.3)
                    border.width: pressed2?2:1
                    Behavior on color { ColorAnimation { duration:80 } }
                    Text { anchors.centerIn:parent; text:index===9?"0":String(index+1)
                           color:"white"; font.pixelSize:13; font.bold:true }
                    MouseArea { anchors.fill:parent
                        onPressed:  root.pressNote(index)
                        onReleased: root.releaseNote(index) }
                }
            }
        }
    }

    // ── Settings button ───────────────────────────────────────────────────────
    Rectangle {
        id: settingsBtn
        anchors.top: parent.top; anchors.right: parent.right
        anchors.margins: 12
        width: 36; height: 36; radius: 18
        color: root.settingsOpen ? Qt.rgba(1,1,1,0.18) : Qt.rgba(1,1,1,0.07)
        border.color: Qt.rgba(1,1,1,0.15)
        Text { anchors.centerIn:parent; text:"⚙"; color:"white"; font.pixelSize:16 }
        MouseArea { anchors.fill:parent; onClicked: root.settingsOpen = !root.settingsOpen }
    }

    // ── Settings panel ────────────────────────────────────────────────────────
    Rectangle {
        anchors.top: settingsBtn.bottom; anchors.right: parent.right
        anchors.topMargin: 6; anchors.rightMargin: 12
        width: 200; height: panelCol.height + 24
        radius: 12
        color: Qt.rgba(0,0,0,0.82)
        border.color: Qt.rgba(1,1,1,0.1)
        visible: root.settingsOpen

        Column {
            id: panelCol
            anchors.top: parent.top; anchors.left: parent.left
            anchors.margins: 14
            spacing: 12
            width: parent.width - 28

            Text { text:"COLOUR MODE"; color:Qt.rgba(1,1,1,0.4)
                   font.pixelSize:9; font.family:"Courier New"; font.letterSpacing:1 }

            // Highlight mode button
            Rectangle {
                width: parent.width; height: 34; radius: 8
                color: root.colourMode < 0.5 ? "#0d2a1a" : Qt.rgba(1,1,1,0.05)
                border.color: root.colourMode < 0.5 ? "#33ffbb" : Qt.rgba(1,1,1,0.1)
                Row {
                    anchors.centerIn: parent; spacing: 8
                    Text { text:"✦"; color: root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.3)
                           font.pixelSize:12; anchors.verticalCenter:parent.verticalCenter }
                    Text { text:"HIGHLIGHT"; color:root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.3)
                           font.pixelSize:11; font.family:"Courier New" }
                }
                MouseArea { anchors.fill:parent; onClicked: root.colourMode=0.0 }
            }

            // Only mode button
            Rectangle {
                width: parent.width; height: 34; radius: 8
                color: root.colourMode > 0.5 ? "#0d2a1a" : Qt.rgba(1,1,1,0.05)
                border.color: root.colourMode > 0.5 ? "#33ffbb" : Qt.rgba(1,1,1,0.1)
                Row {
                    anchors.centerIn: parent; spacing: 8
                    Text { text:"◆"; color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.3)
                           font.pixelSize:12; anchors.verticalCenter:parent.verticalCenter }
                    Text { text:"ONLY"; color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.3)
                           font.pixelSize:11; font.family:"Courier New" }
                }
                MouseArea { anchors.fill:parent; onClicked: root.colourMode=1.0 }
            }

            // Power readout
            Text {
                text:"power: "+root.power.toFixed(1)+"  vel: "+root.powerVel.toFixed(2)
                color:Qt.rgba(1,1,1,0.3); font.pixelSize:9; font.family:"Courier New"
            }
            Text { text:"SHAPE MODE"; color:Qt.rgba(1,1,1,0.4)
                   font.pixelSize:9; font.family:"Courier New"; font.letterSpacing:1 }

            Repeater {
                model: 6
                Rectangle {
                    required property int index
                    width: panelCol.width; height: 28; radius: 6
                    property bool sel: Math.round(root.shapeMode) === index
                    color: sel ? "#0d2a1a" : Qt.rgba(1,1,1,0.04)
                    border.color: sel ? "#33ffbb" : Qt.rgba(1,1,1,0.08)
                    Text {
                        anchors.centerIn: parent
                        text: ["⬡ MANDELBULB","∿ SINE","⬛ MANDELBOX",
                               "◎ JULIA","⚓ BURN SHIP","◠ COSINE"][index]
                        color: sel ? "#33ffbb" : Qt.rgba(1,1,1,0.3)
                        font.pixelSize:10; font.family:"Courier New"
                    }
                    MouseArea { anchors.fill:parent; onClicked: root.shapeMode=index }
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
    // ── Startup popup ─────────────────────────────────────────────────────────
    Rectangle {
        id: popup
        anchors.centerIn: parent
        width: 420; height: 160; radius: 16
        color: Qt.rgba(0,0,0,0.92)
        border.color: Qt.rgba(1,1,1,0.12)
        visible: true
        z: 999

        Column {
            anchors.centerIn: parent
            spacing: 14
            width: parent.width - 48

            Text {
                width: parent.width
                text: "For the people using this — please try the Fractal Explorer version (as this is a mere spinning orb from outside). If it's not yet available, please someone build it. It will be sooooo much more fun."
                color: Qt.rgba(1,1,1,0.75)
                font.pixelSize: 12
                font.family: "Courier New"
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
            }

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 80; height: 28; radius: 14
                color: okma.containsMouse ? "#1a4a2a" : "#0d2a1a"
                border.color: "#33ffbb"
                Behavior on color { ColorAnimation { duration: 80 } }
                Text {
                    anchors.centerIn: parent
                    text: "OK ✓"
                    color: "#33ffbb"
                    font.pixelSize: 11
                    font.family: "Courier New"
                }
                MouseArea {
                    id: okma
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: popup.visible = false
                }
            }
        }
    }
}
