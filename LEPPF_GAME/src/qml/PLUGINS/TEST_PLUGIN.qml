import QtQuick 6.5
import QtQuick.Controls 6.5
import QtWebEngine 6.5
import QtQuick.Dialogs
import "../plugin_interfaces"

Plugin2DInterface {
    id: volumetricGod
    pluginName: "Volumetric Candle God"

    // --- CONFIGURATION ---
    property bool shortCandles: true
    property real climbSpeed: 0.02
    property int bgHeight: 65

    // --- COLOR PROPERTIES (Expanded for Full Standalone Design) ---
    property color waxTop: "#e48825"
    property color waxMiddle: "#833c03" // New: For the deep orange transition
    property color waxBottom: "#1c0900" // New: For the dark base
    property color rimColor: "#d47401"
    property color rimInner: "#eaa121"
    property color flameColor: "#ffffff"
    property color glowColor: "#ff6000"
    property color glowShadow: "#dc8a0c" // New: For the standalone's blue-base shadows

    property string activeTarget: ""
    property bool needsStyleSync: false

    function syncStyles() {
        if (!candleView.isReady) return;
        let js = `(function() {
            if(!document.documentElement) return;
            var r = document.documentElement.style;
            r.setProperty('--w-top', '${waxTop}');
            r.setProperty('--w-mid', '${waxMiddle}');
            r.setProperty('--w-bot', '${waxBottom}');
            r.setProperty('--rm', '${rimColor}');
            r.setProperty('--ri', '${rimInner}');
            r.setProperty('--fc', '${flameColor}');
            r.setProperty('--gc', '${glowColor}');
            r.setProperty('--gs', '${glowShadow}');
            r.setProperty('--wh', '${shortCandles ? "120px" : "300px"}');
            r.setProperty('--wb', '${shortCandles ? "0px" : "40px"}');
            r.setProperty('--bb', '${shortCandles ? "25px" : "100px"}');
        })();`;
        candleView.runJavaScript(js);
        needsStyleSync = false;
    }

    onShortCandlesChanged: needsStyleSync = true
    onWaxTopChanged: needsStyleSync = true
    onWaxMiddleChanged: needsStyleSync = true
    onWaxBottomChanged: needsStyleSync = true
    onRimColorChanged: needsStyleSync = true
    onRimInnerChanged: needsStyleSync = true
    onFlameColorChanged: needsStyleSync = true
    onGlowColorChanged: needsStyleSync = true
    onGlowShadowChanged: needsStyleSync = true

    property var activeStates: ({})
    function onNoteEvent(note, isPressed) {
        let temp = activeStates;
        temp[note] = isPressed;
        activeStates = temp;
    }

    ColorDialog {
        id: colorPicker
        onAccepted: volumetricGod[activeTarget] = selectedColor
    }

    WebEngineView {
        id: candleView
        anchors.fill: parent
        backgroundColor: "transparent"
        property bool isReady: false
        onLoadingChanged: (req) => {
            if(req.status === WebEngineView.LoadSucceededStatus) {
                isReady = true;
                syncStyles();
            }
        }
        Component.onCompleted: loadHtml(htmlContainer)

        readonly property string htmlContainer: `
<!DOCTYPE html>
<html>
<head>
    <style>
        :root {
            --w-top: #e48825; --w-mid: #833c03; --w-bot: #1c0900;
            --rm: #d47401; --ri: #eaa121; --fc: #ffffff; --gc: #ff6000; --gs: #dc8a0c;
            --wh: 120px; --wb: 0px; --bb: 25px;
        }
        *, *:before, *:after { margin: 0; padding: 0; box-sizing: border-box; position: absolute; content: ""; }
        body { background: transparent; overflow: hidden; width: 100vw; height: 100vh; }
        #world { width: 100%; height: 100%; }
        
        .holder { width: 150px; height: 400px; transform: translateX(-50%) scale(0.5); transform-origin: bottom center; }
        .white-key { bottom: var(--wb); z-index: 10; }
        .black-key { bottom: var(--bb); z-index: 5; filter: brightness(0.7); }

        .candle {
          bottom: 0; width: 150px; height: var(--wh); border-radius: 150px / 40px;
          background: linear-gradient(var(--w-top), #e78e0e, var(--w-mid), #4c1a03 50%, var(--w-bot));
          box-shadow: inset 20px -30px 50px 0 rgba(0, 0, 0, 0.4), inset -20px 0 50px 0 rgba(0, 0, 0, 0.4);
        }
        .candle:before {
          width: 100%; height: 40px; border-radius: 50%; border: 2px solid var(--rm);
          background: radial-gradient(var(--ri), #8e4901 45%, var(--rm) 80%);
        }
        .thread {  
          width: 6px; height: 36px; top: -17px; left: 50%; z-index: 1;
          border-radius: 40% 40% 0 0; transform: translateX(-50%);
          background: linear-gradient(#d6994a, #4b232c, #121212, black, #e8bb31 90%);
        }

        .flame {
          width: 24px; height: 0px; left: 50%; transform-origin: 50% 100%;
          transform: translateX(-50%); bottom: 100%; border-radius: 50% 50% 20% 20%;
          background: linear-gradient(var(--fc) 80%, transparent); background-color: var(--fc); 
          opacity: 0;
        }

        /* The Advanced Glow from Standalone */
        .glow {
          width: 26px; height: 60px; border-radius: 50% 50% 35% 35%;
          left: 50%; top: -48px; transform: translateX(-50%);
          background: rgba(0, 133, 255, .7); opacity: 0;
          box-shadow: 0 -40px 30px 0 var(--gs), 0 40px 50px 0 var(--gs);
        }

        .blinking-glow {
          width: 100px; height: 180px; left: 50%; top: -55%; transform: translateX(-50%);
          border-radius: 50%; background: var(--gc); filter: blur(60px); opacity: 0;
        }

        .ignited .flame, .ignited .glow, .ignited .blinking-glow { opacity: 1; transition: opacity 0.3s ease-in; }

        .extinguishing .flame { animation: flickerOut 0.4s forwards; }
        .extinguishing .glow, .extinguishing .blinking-glow { opacity: 0; transition: opacity 0.2s ease-out; }

        /* The Violent 4-Stage Standalone Flicker */
        @keyframes flickerOut {
            0% { opacity: 1; transform: translateX(-50%) scale(1); }
            20% { opacity: 0.8; transform: translateX(-55%) scaleX(0.5) scaleY(1.2); }
            40% { opacity: 1; transform: translateX(-45%) scaleX(0.8) scaleY(0.8); }
            60% { opacity: 0.4; transform: translateX(-50%) scaleX(0.2) scaleY(1.5); }
            100% { opacity: 0; transform: translateX(-50%) translateY(-20px) scale(0); }
        }
    </style>
</head>
<body><div id="world"></div>
    <script>
        const candles = {};
        window.updateSync = function(idx, x, isDown, isBlack, speed, maxH) {
            let world = document.getElementById('world');
            if(!world) return;
            if (!candles[idx]) {
                const div = document.createElement('div');
                div.className = 'holder ' + (isBlack ? 'black-key' : 'white-key');
                div.innerHTML = '<div class="blinking-glow"></div><div class="candle"><div class="thread"></div><div class="glow"></div><div class="flame"></div></div>';
                world.appendChild(div);
                candles[idx] = { el: div, f: div.querySelector('.flame'), b: div.querySelector('.blinking-glow'), h: 0 };
            }
            const c = candles[idx];
            c.el.style.left = x + 'px';
            if (isDown) {
                c.el.classList.remove('extinguishing'); c.el.classList.add('ignited');
                if (c.h < 1.0) c.h += speed;
            } else {
                if(c.el.classList.contains('ignited')) {
                   c.el.classList.remove('ignited'); c.el.classList.add('extinguishing');
                }
                c.h = 0;
            }
            let peakH = (window.innerHeight * (maxH / 100));
            c.f.style.height = (c.h > 0) ? (40 + (c.h * peakH)) + 'px' : '0px';
            c.b.style.opacity = c.h * 0.8;
            // Standalone dynamic scaling
            c.b.style.width = (100 + (c.h * 150)) + 'px';
            c.b.style.height = (180 + (c.h * 200)) + 'px';
        };
    </script>
</body>
</html>`
    }

    // --- SETTINGS UI ---
    Button {
        text: "⚙ Settings"; anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 10; z: 100
        onClicked: settingsPanel.visible = !settingsPanel.visible
    }

    Rectangle {
        id: settingsPanel
        visible: false; anchors.right: parent.right; anchors.top: parent.top; anchors.topMargin: 50
        width: 300; height: 580; color: "#EE111111"; radius: 10; z: 99; border.color: "#444"
        Flickable {
            anchors.fill: parent; contentHeight: col.height + 40; clip: true
            Column {
                id: col; anchors.fill: parent; anchors.margins: 15; spacing: 8
                Text { text: "Physics"; color: "white"; font.bold: true }
                CheckBox { text: "Short Mode"; checked: shortCandles; onToggled: shortCandles = checked; palette.windowText: "white" }
                Text { text: "Max Height: " + Math.round(bgHeight) + "%"; color: "white" }
                Slider { width: 240; from: 10; to: 95; value: bgHeight; onMoved: bgHeight = value }
                Text { text: "Climb Speed"; color: "white" }
                Slider { width: 240; from: 0.005; to: 0.1; value: climbSpeed; onMoved: climbSpeed = value }

                Rectangle { height: 1; width: parent.width; color: "#333" }
                Text { text: "Wax Colors"; color: "white"; font.bold: true }
                ColorRow { label: "Top"; cVal: waxTop; target: "waxTop" }
                ColorRow { label: "Middle"; cVal: waxMiddle; target: "waxMiddle" }
                ColorRow { label: "Bottom"; cVal: waxBottom; target: "waxBottom" }

                Text { text: "Flame & Light"; color: "white"; font.bold: true }
                ColorRow { label: "Flame"; cVal: flameColor; target: "flameColor" }
                ColorRow { label: "Main Glow"; cVal: glowColor; target: "glowColor" }
                ColorRow { label: "Shadows"; cVal: glowShadow; target: "glowShadow" }
            }
        }
    }

    component ColorRow: Row {
        property string label: ""; property color cVal: "white"; property string target: ""
        spacing: 10
        Text { text: label; color: "white"; width: 80; anchors.verticalCenter: parent.verticalCenter; font.pixelSize: 11 }
        Rectangle { width: 30; height: 20; color: cVal; radius: 3; border.color: "white"
            MouseArea { anchors.fill: parent; onClicked: { activeTarget = target; colorPicker.open() } }
        }
        Button { text: "Set"; scale: 0.7; onClicked: { activeTarget = target; colorPicker.open() } }
    }

    Timer {
        interval: 16; running: true; repeat: true
        onTriggered: {
            if (!candleView.isReady || !keys) return;
            if (needsStyleSync) syncStyles();
            let keyList = Object.keys(keys);
            for (let i = 0; i < keyList.length; i++) {
                let noteName = keyList[i];
                let keyObj = keys[noteName];
                let pos = volumetricGod.mapFromItem(keyObj, keyObj.width / 2, 0);
                candleView.runJavaScript(`if(window.updateSync) updateSync(${i}, ${pos.x}, ${activeStates[noteName] || false}, ${noteName.includes("#")}, ${climbSpeed}, ${bgHeight});`);
            }
        }
    }
}