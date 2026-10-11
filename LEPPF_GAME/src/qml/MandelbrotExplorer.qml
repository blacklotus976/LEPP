import QtQuick 6.5
import QtQuick.Window 6.5

Window {
    id: root
    width: 1000
    height: 800
    visible: true
    title: "Mandelbrot Explorer"
    color: "#000000"

    // cx/cy = screen center. zoom = fractal units per pixel.
    // We start centered on a boundary point so boundary is always visible.
    // Movement just pans smoothly. Zoom scales around cx/cy.
    // No snapping during movement — the fractal boundary moves with us naturally.

    property real cx:   -0.5
    property real cy:    0.0
    property real zoom:  0.004

    readonly property real maxIter: Math.min(600, Math.max(80,
        Math.round(60.0 * Math.log(1.0 / Math.max(zoom, 1e-8)) / Math.LN10)))

    property int  heldDirX:   0
    property int  heldDirY:   0
    property bool navHeld:    false
    property bool zoomingIn:  false
    property bool zoomingOut: false

    // ── Escape test (only used for initial landing) ───────────────────────────
    function esc(px, py) {
        var x=0.0, y=0.0, x2=0.0, y2=0.0
        for (var i=0; i<128; i++) {
            y=2.0*x*y+py; x=x2-y2+px; x2=x*x; y2=y*y
            if (x2+y2>4.0) return 1
        }
        return 0
    }

    // ── One-time: land exactly on boundary at startup ─────────────────────────
    function initialSnap() {
        var cs = esc(cx, cy)
        for (var ring=1; ring<=100; ring++) {
            var r = zoom * ring * 3
            for (var a=0; a<32; a++) {
                var angle = (a/32.0)*6.2831853
                var tx = cx + Math.cos(angle)*r
                var ty = cy + Math.sin(angle)*r
                if (esc(tx,ty) !== cs) {
                    // Bisect to land exactly on edge
                    var x0=cx, y0=cy, x1=tx, y1=ty
                    for (var k=0; k<12; k++) {
                        var mx=(x0+x1)*0.5, my=(y0+y1)*0.5
                        if (esc(mx,my)===cs) { x0=mx; y0=my }
                        else                 { x1=mx; y1=my }
                    }
                    cx = (x0+x1)*0.5
                    cy = (y0+y1)*0.5
                    return
                }
            }
        }
    }

    Component.onCompleted: initialSnap()

    // ── 60fps tick — ONLY direct property updates, zero searching ────────────
    Timer {
        interval: 16
        repeat:   true
        running:  root.navHeld || root.zoomingIn || root.zoomingOut

        onTriggered: {
            // Zoom: scale around current center. Nothing else changes.
            if (root.zoomingIn)  root.zoom = Math.max(root.zoom * 0.985, 1e-7)
            if (root.zoomingOut) root.zoom = Math.min(root.zoom / 0.985, 0.006)

            // Pan: move center by fixed pixels per frame. Smooth, no search.
            // 1.5px per frame × 60fps = 90px/sec — gentle glide
            if (root.navHeld) {
                root.cx += root.heldDirX * root.zoom * 1.5
                root.cy += root.heldDirY * root.zoom * 1.5
            }
        }
    }

    // ── Renderer ──────────────────────────────────────────────────────────────
    Item {
        id: canvas
        anchors.fill: parent
        focus: true

        Keys.onPressed: (e) => {
            switch(e.key) {
                case Qt.Key_Plus:  case Qt.Key_Equal:
                    root.zoomingIn=true; break
                case Qt.Key_Minus: case Qt.Key_Underscore:
                    root.zoomingOut=true; break
                case Qt.Key_Up:
                    root.heldDirX=0;  root.heldDirY=-1; root.navHeld=true; break
                case Qt.Key_Down:
                    root.heldDirX=0;  root.heldDirY= 1; root.navHeld=true; break
                case Qt.Key_Left:
                    root.heldDirX=-1; root.heldDirY=0;  root.navHeld=true; break
                case Qt.Key_Right:
                    root.heldDirX= 1; root.heldDirY=0;  root.navHeld=true; break
            }
        }
        Keys.onReleased: (e) => {
            switch(e.key) {
                case Qt.Key_Plus:  case Qt.Key_Equal:
                    root.zoomingIn=false; break
                case Qt.Key_Minus: case Qt.Key_Underscore:
                    root.zoomingOut=false; break
                case Qt.Key_Up: case Qt.Key_Down:
                case Qt.Key_Left: case Qt.Key_Right:
                    root.navHeld=false; break
            }
        }

        ShaderEffect {
            anchors.fill: parent
            property real centerX: root.cx
            property real centerY: root.cy
            property real zoom:    root.zoom
            property real ratio:   width / height
            property real maxIter: root.maxIter
            fragmentShader: "mandelbrot.qsb"
        }
    }

    MouseArea {
        anchors.fill: parent
        onWheel: (w) => {
            if (w.angleDelta.y > 0) root.zoomingIn=true
            else root.zoomingOut=true
            wheelStop.restart()
        }
    }
    Timer {
        id: wheelStop; interval: 120
        onTriggered: { root.zoomingIn=false; root.zoomingOut=false }
    }

    // ── HUD ───────────────────────────────────────────────────────────────────
    Rectangle {
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: 24
        width: row.width + 44; height: 58; radius: 29
        color: Qt.rgba(0,0,0,0.7); border.color: Qt.rgba(1,1,1,0.07)

        Row {
            id: row
            anchors.centerIn: parent
            spacing: 8

            NavBtn {
                lbl: "↑"
                onBtnPressed:  { root.heldDirX=0;  root.heldDirY=-1; root.navHeld=true  }
                onBtnReleased: { root.navHeld=false }
            }
            NavBtn {
                lbl: "↓"
                onBtnPressed:  { root.heldDirX=0;  root.heldDirY= 1; root.navHeld=true  }
                onBtnReleased: { root.navHeld=false }
            }
            NavBtn {
                lbl: "←"
                onBtnPressed:  { root.heldDirX=-1; root.heldDirY=0;  root.navHeld=true  }
                onBtnReleased: { root.navHeld=false }
            }
            NavBtn {
                lbl: "→"
                onBtnPressed:  { root.heldDirX= 1; root.heldDirY=0;  root.navHeld=true  }
                onBtnReleased: { root.navHeld=false }
            }

            Rectangle { width:1; height:26; color:Qt.rgba(1,1,1,0.1); anchors.verticalCenter:parent.verticalCenter }

            NavBtn {
                lbl: "＋"; accent: true
                onBtnPressed:  { root.zoomingIn=true   }
                onBtnReleased: { root.zoomingIn=false   }
            }
            NavBtn {
                lbl: "－"; accent: true
                onBtnPressed:  { root.zoomingOut=true  }
                onBtnReleased: { root.zoomingOut=false }
            }
        }
    }

    Text {
        anchors.top:parent.top; anchors.left:parent.left; anchors.margins:12
        color:Qt.rgba(1,1,1,0.3); font.pixelSize:10; font.family:"Courier New"
        text:"cx:"+root.cx.toFixed(8)+"  cy:"+root.cy.toFixed(8)+
             "  ×"+(1.0/root.zoom).toFixed(0)+"  iter:"+root.maxIter
    }
    Text {
        anchors.top:parent.top; anchors.right:parent.right; anchors.margins:12
        color: root.zoom < 1e-6 ? "#ff6644" : Qt.rgba(1,1,1,0.15)
        font.pixelSize:10; font.family:"Courier New"
        text: root.zoom < 1e-6 ? "⚠ float precision limit" : "precision ok"
    }

    component NavBtn: Rectangle {
        id: nb
        property string lbl: ""
        property bool accent: false
        signal btnPressed()
        signal btnReleased()

        width:40; height:40; radius:20
        color: ma.pressed      ? Qt.rgba(1,1,1,0.28)
             : ma.containsMouse ? Qt.rgba(1,1,1,0.12)
             :                    Qt.rgba(1,1,1,0.05)
        border.color: accent ? Qt.rgba(0.2,0.9,0.55,0.4) : Qt.rgba(1,1,1,0.1)
        border.width: 1
        Behavior on color { ColorAnimation { duration:60 } }
        Text {
            anchors.centerIn: parent
            text: nb.lbl
            color: nb.accent ? "#33ffbb" : "#ffffff"
            font.pixelSize: 16
        }
        MouseArea {
            id: ma; anchors.fill: parent; hoverEnabled: true
            onPressed:  nb.btnPressed()
            onReleased: nb.btnReleased()
        }
    }
}
