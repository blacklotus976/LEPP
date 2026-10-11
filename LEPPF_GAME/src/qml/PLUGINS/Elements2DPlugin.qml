import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtQuick.Dialogs 6.5 // <--- ADD THIS
import "../plugin_interfaces"

Plugin2DInterface {
    id: elementalPlugin
    pluginName: "Elemental Optimized"

    property var activeStates: ({})
    property string selectedElement: "Flames"
    property color themeColor: "#ff4500"
    property int climbSpeed: 3 // Default speed (rows per frame)
    readonly property int noteCols: 12
    readonly property int noteRows: 100
    readonly property string fireChars: " .:-=+*#%@"
    property string lightningState: "idle"
    property real bgOpacity: 0.5 // Default to 50%

    // Background Properties
    property bool bgEnabled: false
    property string bgElement: "Flames"
    property color bgColor: "#88ff4500"
    property int bgHeight: 20
    property real bgDensity: 0.5
    property var bgGrid: []
    property real bgResolution: 5.0 // Default to 5x as requested
    property color bgThemeColor: "#ff4500" // Separate from the global themeColor

    function onNoteEvent(note, isPressed) {
        let temp = activeStates;
        temp[note] = isPressed;
        activeStates = temp;
        activeStatesChanged();
    }
    // ADD THIS DIALOG
    ColorDialog {
        id: bgColorPicker
        title: "Select Background Fire Color"
        selectedColor: elementalPlugin.bgThemeColor
        onAccepted: elementalPlugin.bgThemeColor = selectedColor
    }

    Rectangle {
        anchors.fill: parent
        color: "transparent"

        // --- OPTIMIZED BACKGROUND LAYER ---
        // --- THE "FINAL FORM" SHADER ---
        // --- THE ALPHABET CAPTURE ---
        ShaderEffect {
            id: bgLayer
            anchors.fill: parent
            visible: bgEnabled
            z: 0
            opacity: elementalPlugin.bgOpacity // Bind the new property here

            // BIND DIRECTLY: Use the ID 'elementalPlugin' defined at the top of your file
            property real bgHeight: elementalPlugin.bgHeight / 100.0
            property real bgResolution: elementalPlugin.bgResolution
            property color themeColor: elementalPlugin.bgThemeColor

            property real time: 0

            // Force redraw on change
            onBgHeightChanged: {
                bgLayer.update();
            }

            onBgResolutionChanged: {
                bgLayer.update();
            }
            onThemeColorChanged: {
                bgLayer.update();
            }

            fragmentShader: "FireShader.frag.qsb"
            // fragmentShader: bgElement === "Flames" ? "FireShader.frag.qsb" : "SmokeShader.frag.qsb"
            NumberAnimation on time {
                from: 0; to: 1000; duration: 60000; loops: Animation.Infinite
                running: bgEnabled
            }
        }


        // --- FOREGROUND REPEATER ---
        Repeater {
            id: repeater
            model: keys ? Object.keys(keys) : []
            z: 2
            Item {
                property string noteName: modelData
                property var keyObj: keys[noteName]
                property bool isDown: elementalPlugin.activeStates[noteName] || false
                property real strength: 0.0
                property var localGrid: []

                x: keyObj ? elementalPlugin.mapFromItem(keyObj, 0, 0).x - (keyObj.width * 0.25) : 0
                width: keyObj ? keyObj.width * 1.5 : 40
                anchors.top: parent.top
                height: keyObj ? elementalPlugin.mapFromItem(keyObj, 0, 0).y : parent.height

                Component.onCompleted: {
                    let g = new Array(noteRows);
                    for(let y=0; y<noteRows; y++) g[y] = new Array(noteCols).fill(" ");
                    localGrid = g;
                }
                // ADD THIS TIMER HERE:
                Timer {
                    interval: 16 // ~60 FPS
                    running: true
                    repeat: true
                    onTriggered: parent.step()
                }
                // function step() {
                //     if (selectedElement === "None") { display.text = ""; return; } // Hide foreground
                //     if (!localGrid || localGrid.length === 0) return;
                //     if (isDown) strength = Math.min(strength + 0.25, 1.0);
                //     else strength = Math.max(strength - 0.1, 0.0);
                //
                //     if (selectedElement === "Lightning") {
                //         let charHeight = display.font.pixelSize * display.lineHeight;
                //         let actualRows = Math.floor(parent.height / charHeight) - 1;
                //         if (localGrid.length < actualRows) {
                //             let tempG = new Array(actualRows);
                //             for (let i = 0; i < actualRows; i++) tempG[i] = new Array(noteCols).fill(" ");
                //             localGrid = tempG;
                //         }
                //
                //         if (isDown) lightningState = "struck";
                //         else if (lightningState === "struck") lightningState = "fading";
                //
                //         if (lightningState === "idle") { display.text = ""; return; }
                //
                //         if (lightningState === "struck") {
                //             for (let i = 0; i < actualRows; i++) localGrid[i].fill(" ");
                //             let lx = Math.floor(noteCols / 2);
                //             for (let ly = 0; ly < actualRows; ly++) {
                //                 localGrid[ly][lx] = "|";
                //                 if (Math.random() > 0.7) {
                //                     lx = Math.max(0, Math.min(noteCols-1, lx + (Math.random() > 0.5 ? 1 : -1)));
                //                     localGrid[ly][lx] = (lx < Math.floor(noteCols / 2)) ? "/" : "\\";
                //                 }
                //             }
                //         } else if (lightningState === "fading") {
                //             let hasContent = false;
                //             for (let y = 0; y < actualRows; y++) {
                //                 if (!localGrid[y]) continue;
                //                 for (let x = 0; x < noteCols; x++) {
                //                     let c = localGrid[y][x];
                //                     if (c !== " ") {
                //                         let r = Math.random();
                //                         if (c === "|" || c === "/" || c === "\\") { if (r > 0.7) localGrid[y][x] = ":"; hasContent = true; }
                //                         else if (c === ":") { if (r > 0.7) localGrid[y][x] = "."; hasContent = true; }
                //                         else if (c === ".") { if (r > 0.8) localGrid[y][x] = " "; else hasContent = true; }
                //                     }
                //                 }
                //             }
                //             if (!hasContent) lightningState = "idle";
                //         }
                //         let lightningOut = "";
                //         for (let ly = 0; ly < actualRows; ly++) if (localGrid[ly]) lightningOut += localGrid[ly].join("") + "\n";
                //         display.text = lightningOut;
                //     } else {
                //         let g = localGrid;
                //         for (let y = 0; y < noteRows - 1; y++) {
                //             let isTop25 = (y < noteRows * 0.25);
                //             for (let x = 0; x < noteCols; x++) {
                //                 if (isTop25) g[y][x] = (Math.random() > 0.75) ? " " : g[y+1][x];
                //                 else g[y][x] = (!isDown && Math.random() > strength) ? " " : g[y+1][x];
                //             }
                //         }
                //         let lastRow = g[noteRows-1];
                //         let chars = (selectedElement === "Flames") ? fireChars : " .:,;ivxXHW#";
                //         for (let x = 0; x < noteCols; x++) lastRow[x] = (strength > 0.1 && Math.random() < 0.6 * strength) ? chars[Math.floor(Math.random() * chars.length)] : " ";
                //         localGrid = g;
                //         let out = "";
                //         for (let y = 0; y < noteRows; y++) out += g[y].join("") + "\n";
                //         display.text = out;
                //     }
                // }

                function step() {
    if (selectedElement === "None") { display.text = ""; return; }
    if (!localGrid || localGrid.length === 0) return;

    // 1. STRENGTH LOGIC
    if (isDown) strength = Math.min(strength + 0.5, 1.0);
    else strength = Math.max(strength - 0.1, 0.0);

    // Stop if everything is empty
    if (!isDown && strength <= 0 && localGrid[localGrid.length - 1][0] === " ") {
        if (display.text !== "") display.text = "";
        return;
    }

    let speed = elementalPlugin.climbSpeed;
    let isSmoke = (selectedElement === "Smoke");

    // --- MODE: LIGHTNING (Restored Original Version) ---
    if (selectedElement === "Lightning") {
        let charHeight = display.font.pixelSize * display.lineHeight;
        let actualRows = Math.floor(parent.height / charHeight) - 1;

        // Ensure grid size matches screen height
        if (localGrid.length < actualRows) {
            let tempG = new Array(actualRows);
            for (let i = 0; i < actualRows; i++) tempG[i] = new Array(noteCols).fill(" ");
            localGrid = tempG;
        }

        if (isDown) lightningState = "struck";
        else if (lightningState === "struck") lightningState = "fading";

        if (lightningState === "idle") { display.text = ""; return; }

        if (lightningState === "struck") {
            for (let i = 0; i < actualRows; i++) localGrid[i].fill(" ");
            let lx = Math.floor(noteCols / 2);
            for (let ly = 0; ly < actualRows; ly++) {
                localGrid[ly][lx] = "|";
                if (Math.random() > 0.7) {
                    lx = Math.max(0, Math.min(noteCols-1, lx + (Math.random() > 0.5 ? 1 : -1)));
                    localGrid[ly][lx] = (lx < Math.floor(noteCols / 2)) ? "/" : "\\";
                }
            }
        } else if (lightningState === "fading") {
            let hasContent = false;
            for (let y = 0; y < actualRows; y++) {
                if (!localGrid[y]) continue;
                for (let x = 0; x < noteCols; x++) {
                    let c = localGrid[y][x];
                    if (c !== " ") {
                        let r = Math.random();
                        if (c === "|" || c === "/" || c === "\\") { if (r > 0.7) localGrid[y][x] = ":"; hasContent = true; }
                        else if (c === ":") { if (r > 0.7) localGrid[y][x] = "."; hasContent = true; }
                        else if (c === ".") { if (r > 0.8) localGrid[y][x] = " "; else hasContent = true; }
                    }
                }
            }
            if (!hasContent) lightningState = "idle";
        }

        let lightningOut = "";
        for (let ly = 0; ly < actualRows; ly++) if (localGrid[ly]) lightningOut += localGrid[ly].join("") + "\n";
        display.text = lightningOut;
    }
    // --- MODE: SMOKE (Gaseous Decay Logic) ---
    else if (isSmoke) {
        let smokeChars = " .,:;irsXA253hMHGS#9B&@";
        let g = localGrid;

        for (let y = 0; y < noteRows; y++) {
            for (let x = 0; x < noteCols; x++) {
                let srcY = Math.min(noteRows - 1, y + speed);
                let drift = 2;
                let srcX = Math.max(0, Math.min(noteCols - 1, x + Math.floor(Math.random() * (drift * 2 + 1)) - drift));

                if (y < noteRows - speed) {
                    let charBelow = g[srcY][srcX];
                    let idx = smokeChars.indexOf(charBelow);
                    if (idx > 0) {
                        let newIdx = Math.max(0, idx - Math.floor(Math.random() * 2));
                        g[y][x] = smokeChars[newIdx];
                    } else {
                        g[y][x] = " ";
                    }
                }
            }
        }
        for (let i = 1; i <= speed; i++) {
            let targetRow = g[noteRows - i];
            for (let x = 0; x < noteCols; x++) {
                if (strength > 0.1 && Math.random() < 0.5 * strength) {
                    let startIdx = Math.floor(smokeChars.length * 0.6);
                    targetRow[x] = smokeChars[startIdx + Math.floor(Math.random() * (smokeChars.length - startIdx))];
                } else {
                    targetRow[x] = " ";
                }
            }
        }
        let out = "";
        for (let y = 0; y < noteRows; y++) out += g[y].join("") + "\n";
        display.text = out;
    }
    // --- MODE: FLAMES (Universal Climb Logic) ---
    else {
        let g = localGrid;
        for (let y = 0; y < noteRows; y++) {
            for (let x = 0; x < noteCols; x++) {
                let srcY = Math.min(noteRows - 1, y + speed);
                let drift = 1;
                let srcX = Math.max(0, Math.min(noteCols - 1, x + Math.floor(Math.random() * (drift * 2 + 1)) - drift));
                if (y < noteRows - speed) {
                    let pixelBelow = g[srcY][srcX];
                    if (!isDown && Math.random() > (strength + 0.2)) g[y][x] = " ";
                    else g[y][x] = pixelBelow;
                }
            }
        }
        for (let x = 0; x < noteCols; x++) {
            for (let y = 0; y < noteRows; y++) {
                if (g[y][x] !== " ") {
                    if (Math.random() > 0.5) g[y][x] = " ";
                    break;
                }
            }
        }
        for (let i = 1; i <= speed; i++) {
            let targetRow = g[noteRows - i];
            for (let x = 0; x < noteCols; x++) {
                if (strength > 0.1 && Math.random() < 0.9) targetRow[x] = fireChars[Math.floor(Math.random() * fireChars.length)];
                else targetRow[x] = " ";
            }
        }
        let out = "";
        for (let y = 0; y < noteRows; y++) out += g[y].join("") + "\n";
        display.text = out;
    }
}

                Rectangle { anchors.fill: parent; color: "transparent" }
                // Text {
                //     id: display; width: parent.width; anchors.bottom: parent.bottom
                //     height: selectedElement === "Lightning" ? parent.height : (font.pixelSize * lineHeight * noteRows)
                //     font.family: "Monospace"; font.pixelSize: (parent.width / noteCols) * 1.2; font.bold: true; lineHeight: 0.65
                //     color: selectedElement === "Flames" ? themeColor : (selectedElement === "Smoke" ? "#888" : "#00f2ff")
                //     verticalAlignment: Text.AlignBottom; horizontalAlignment: Text.AlignHCenter
                // }
                Text {
                    id: display
                    width: parent.width
                    anchors.bottom: parent.bottom
                    height: parent.height // Fill the column
                    font.family: "Monospace"
                    font.pixelSize: (parent.width / noteCols) * 1.2
                    font.bold: true
                    lineHeight: 0.65
                    color: selectedElement === "Flames" ? themeColor : (selectedElement === "Smoke" ? "#aaa" : "#00f2ff")

                    // THIS MAKES IT VISIBLE ABOVE THE FIRE
                    style: Text.Outline
                    styleColor: "black"

                    verticalAlignment: Text.AlignBottom
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }
    }

    // --- UPDATED MENU ---
    Item {
    anchors.fill: parent; z: 10

    Rectangle {
        id: menuContent
        anchors.centerIn: parent
        width: 240
        // Fix: Height is dynamic based on content but capped at 300
        height: Math.min(300, scrollArea.contentHeight + 40)
        color: "#cc000000"
        radius: 8
        visible: false
        border.color: themeColor

        ScrollView {
            id: scrollArea
            anchors.fill: parent
            anchors.margins: 10
            clip: true
            ScrollBar.vertical.policy: ScrollBar.AsNeeded

            ColumnLayout {
                width: parent.width - 15 // Leave room for scrollbar
                spacing: 8

                Label { text: "ELEMENTAL CONFIG"; color: "white"; font.bold: true; Layout.alignment: Qt.AlignHCenter }

                Button { text: "Mode: " + selectedElement; Layout.fillWidth: true; onClicked: { let p = ["Flames", "Smoke", "Lightning", "None"]; selectedElement = p[(p.indexOf(selectedElement) + 1) % 4]; } }

                Label {
                    text: "Rise Speed: " + elementalPlugin.climbSpeed
                    color: "white"
                    font.pixelSize: 10
                    visible: selectedElement === "Flames" || selectedElement === "Smoke"
                }

                Slider {
                    from: 1; to: 8; stepSize: 1
                    value: elementalPlugin.climbSpeed
                    Layout.fillWidth: true
                    visible: selectedElement === "Flames" || selectedElement === "Smoke"
                    Layout.preferredHeight: visible ? -1 : 0
                    onMoved: elementalPlugin.climbSpeed = value
                }

                Row { spacing: 5; Layout.alignment: Qt.AlignHCenter
                    Repeater { model: ["#ff4500", "#00ffff", "#8000ff", "#00ff00", "#ffffff"]
                        Rectangle { width: 30; height: 30; radius: 15; color: modelData; border.width: themeColor == color ? 2 : 0; border.color: "white"
                            MouseArea { anchors.fill: parent; onClicked: themeColor = parent.color } } } }

                Rectangle { height: 1; Layout.fillWidth: true; color: "#44ffffff" }

                Button { text: "Global BG: " + (bgEnabled ? "ON" : "OFF"); Layout.fillWidth: true; onClicked: bgEnabled = !bgEnabled }
                // --- ADDED OPACITY CONTROLS ---
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: bgEnabled // Only show when BG is on
                    spacing: 2
                    Label {
                        text: "BG Opacity: " + Math.round(elementalPlugin.bgOpacity * 100) + "%"
                        color: "white"
                        font.pixelSize: 10
                    }
                    Slider {
                        from: 0.0; to: 1.0; stepSize: 0.05
                        value: elementalPlugin.bgOpacity
                        Layout.fillWidth: true
                        onMoved: elementalPlugin.bgOpacity = value
                    }
                }
                Label { text: "BG Height: " + elementalPlugin.bgHeight; color: "white"; font.pixelSize: 10 }
                Slider {
                    from: 5; to: 100; value: elementalPlugin.bgHeight
                    Layout.fillWidth: true
                    onMoved: elementalPlugin.bgHeight = value
                }

                Label { text: "BG Resolution: " + bgResolution.toFixed(1) + "x"; color: "white"; font.pixelSize: 10 }
                Slider {
                    from: 1.0; to: 10.0; stepSize: 0.5; value: bgResolution
                    Layout.fillWidth: true
                    onMoved: elementalPlugin.bgResolution = value
                }

                Label { text: "Background Color:"; color: "white"; font.pixelSize: 10 }
                Button {
                    Layout.fillWidth: true
                    contentItem: Row {
                        spacing: 10; anchors.centerIn: parent
                        Rectangle { width: 16; height: 16; radius: 8; color: bgThemeColor; border.color: "white" }
                        Text { text: "Set Custom BG Color"; color: "white" }
                    }
                    onClicked: bgColorPicker.open()
                }

                Button { text: "CLOSE"; Layout.fillWidth: true; onClicked: menuContent.visible = false }
            }
        }
    }

    // Toggle Button
    Rectangle {
        anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 10
        width: 30; height: 30; radius: 4; color: "#22ffffff"
        Text { text: "⚙"; color: "white"; anchors.centerIn: parent }
        MouseArea { anchors.fill: parent; onClicked: menuContent.visible = !menuContent.visible }
    }
}
}