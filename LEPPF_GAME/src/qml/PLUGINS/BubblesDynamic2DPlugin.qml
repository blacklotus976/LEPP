import QtQuick 6.5
import QtQuick.Particles 2.15
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtQuick.Dialogs 6.5
import "../PLUGIN_INTERFACES"

Plugin2DInterface {
    id: bubblePluginAdvanced
    pluginName: "BubbleSpam Advanced"

    property var activeStates: ({})
    property string currentMode: "Single"
    property color selectedColor: "#00ffff"
    property color burstColor: "#00ffff"
    property var multiMap: ({})
    property string targetNote: ""
    property real flowIntensity: 1.0

    function onNoteEvent(note, isPressed) {
        if (isPressed && currentMode === "Random Same") {
            burstColor = Qt.rgba(Math.random(), Math.random(), Math.random(), 1);
        }
        let temp = activeStates;
        temp[note] = isPressed;
        activeStates = temp;
        activeStatesChanged();
    }

    // This function builds the SVG using your color as the bubble's "tint" and border
    function getBubbleSVG(inkColor) {
        return "data:image/svg+xml;utf8,
            <svg width='100' height='100' xmlns='http://www.w3.org/2000/svg'>
                <defs>
                    <radialGradient id='grad' cx='50%' cy='50%' r='50%' fx='35%' fy='35%'>
                        <stop offset='0%' style='stop-color:white; stop-opacity:0.5' />
                        <stop offset='70%' style='stop-color:" + inkColor + "; stop-opacity:0.3' />
                        <stop offset='100%' style='stop-color:" + inkColor + "; stop-opacity:0.1' />
                    </radialGradient>
                </defs>
                <circle cx='50' cy='50' r='45' fill='url(%23grad)' stroke='" + inkColor + "' stroke-width='3' stroke-opacity='0.8' />
                <circle cx='35' cy='35' r='10' fill='white' fill-opacity='0.6' />
            </svg>";
    }

    ColorDialog {
        id: customPicker
        title: "Select Bubble Color"
        selectedColor: bubblePluginAdvanced.selectedColor
        onAccepted: {
            if (targetNote === "") { bubblePluginAdvanced.selectedColor = selectedColor }
            else {
                let map = multiMap;
                map[targetNote] = selectedColor;
                multiMap = map;
                multiMapChanged();
            }
        }
    }

    // --- Background & UI ---
    // --- UI & TINT LAYER ---
    // We use an Item instead of a Rectangle so it's transparent by default
    Item {
        id: uiContainer
        anchors.fill: parent
        z: 1 // Sits above the backgroundSystem (z: -10) but below particles (z: default)

        // Settings Button (Top Right)
        Rectangle {
            id: settingsBtn
            anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 15
            width: 30; height: 30; radius: 15;
            color: btnMouse.containsMouse ? "#66ffffff" : "#22ffffff"
            opacity: btnMouse.containsMouse ? 1.0 : 0.3
            visible: !menuBox.visible
            Text { text: "⚙"; anchors.centerIn: parent; color: "white"; font.pixelSize: 16 }
            MouseArea {
                id: btnMouse; anchors.fill: parent; hoverEnabled: true
                onClicked: menuBox.visible = true
            }
        }

        // The Settings Menu
        Rectangle {
            id: menuBox
            anchors.centerIn: parent
            width: 380; height: 500; color: "#f0111111"; border.color: "#00ffff"; radius: 12
            visible: false; z: 100

            Column {
                anchors.fill: parent; anchors.margins: 20; spacing: 15
                Text { text: "AQUATIC SETTINGS"; color: "#00ffff"; font.bold: true; font.pixelSize: 18 }

                Grid {
                    columns: 2; spacing: 8; width: parent.width
                    Repeater {
                        model: ["Single", "Random Same", "Random Random", "Multi"]
                        Rectangle {
                            width: 165; height: 35; radius: 6
                            color: bubblePluginAdvanced.currentMode === modelData ? "#00ffff" : "#222"
                            Text {
                                text: modelData; anchors.centerIn: parent;
                                color: bubblePluginAdvanced.currentMode === modelData ? "black" : "white";
                                font.pixelSize: 11
                            }
                            MouseArea { anchors.fill: parent; onClicked: bubblePluginAdvanced.currentMode = modelData }
                        }
                    }
                }

                Rectangle {
                    width: parent.width; height: 260; color: "#000"; radius: 8; clip: true
                    // ... (Inner color selection logic stays exactly as you had it) ...
                    Row {
                        anchors.centerIn: parent; spacing: 12; visible: bubblePluginAdvanced.currentMode === "Single"
                        Repeater {
                            model: ["#00ffff", "#add8e6", "#7fffd4", "#ffffff", "#ff00ff", "custom"]
                            Rectangle {
                                width: 35; height: 35; radius: 18; color: modelData === "custom" ? "#333" : modelData
                                border.width: (bubblePluginAdvanced.selectedColor == color) ? 3 : 1
                                border.color: "white"
                                Text { text: "✎"; visible: modelData === "custom"; anchors.centerIn: parent; color: "white" }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        if (modelData === "custom") { targetNote = ""; customPicker.open(); }
                                        else { bubblePluginAdvanced.selectedColor = modelData; }
                                    }
                                }
                            }
                        }
                    }

                    Flickable {
                        anchors.fill: parent; contentHeight: multiCol.height; visible: bubblePluginAdvanced.currentMode === "Multi"
                        Column {
                            id: multiCol; width: parent.width; spacing: 10; anchors.margins: 10
                            Repeater {
                                model: keys ? Object.keys(keys).sort((a,b) => keys[a].x - keys[b].x) : []
                                Row {
                                    id: noteRow
                                    spacing: 10; width: 340; height: 30
                                    Text { text: modelData; color: "#00ffff"; width: 45; font.bold: true; anchors.verticalCenter: parent.verticalCenter }
                                    Row {
                                        spacing: 8
                                        Repeater {
                                            model: ["#00ffff", "#add8e6", "#7fffd4", "#ffffff", "custom"]
                                            Rectangle {
                                                width: 24; height: 24; radius: 12
                                                color: modelData === "custom" ? "#333" : modelData
                                                border.width: (bubblePluginAdvanced.multiMap[noteRow.modelData] || "#00ffff") == color ? 2 : 0
                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: {
                                                        if (modelData === "custom") { targetNote = noteRow.modelData; customPicker.open(); }
                                                        else {
                                                            let map = bubblePluginAdvanced.multiMap;
                                                            map[noteRow.modelData] = modelData;
                                                            bubblePluginAdvanced.multiMap = map;
                                                            bubblePluginAdvanced.multiMapChanged();
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                Rectangle {
                    width: parent.width; height: 45; radius: 8; color: "#00ffff"
                    Text { text: "CLOSE"; anchors.centerIn: parent; color: "black"; font.bold: true }
                    MouseArea { anchors.fill: parent; onClicked: menuBox.visible = false }
                }
            }
        }
    }

    // --- Particle Logic ---
    ParticleSystem {
        id: bubbleSystem
        anchors.fill: parent

        ImageParticle {
            system: bubbleSystem
            groups: ["global"]
            source: getBubbleSVG(currentMode === "Single" ? selectedColor : (currentMode === "Random Same" ? burstColor : "white"))
            colorVariation: currentMode === "Random Random" ? 1.0 : 0.0
            alpha: 0.7
            entryEffect: ImageParticle.Fade
            visible: currentMode !== "Multi"
        }

        Wander { system: bubbleSystem; groups: ["global"]; pace: 150; xVariance: 60 }

        Repeater {
            model: keys ? Object.keys(keys) : []
            Item {
                id: emitterProxy
                readonly property string nName: modelData
                readonly property var kObj: keys[nName]
                readonly property bool isDown: bubblePluginAdvanced.activeStates[nName] || false

                x: kObj ? bubblePluginAdvanced.mapFromItem(kObj, kObj.width / 2, 0).x : 0
                y: bubblePluginAdvanced.height - 5

                // Boiling Ramp Logic
                property real holdRamp: 0.0
                NumberAnimation on holdRamp { running: emitterProxy.isDown; from: 0.2; to: 1.0; duration: 1500 }
                NumberAnimation on holdRamp { running: !emitterProxy.isDown; to: 0; duration: 300 }

                Emitter {
                    system: bubbleSystem
                    enabled: emitterProxy.holdRamp > 0.05
                    emitRate: 40 * emitterProxy.holdRamp
                    lifeSpan: 2000; size: 15; endSize: 40
                    group: (bubblePluginAdvanced.currentMode === "Multi") ? nName : "global"
                    velocity: AngleDirection {
                        angle: 270; angleVariation: 20
                        magnitude: 170 * (maxHeight || 0.7)
                    }
                }

                ImageParticle {
                    system: bubbleSystem
                    groups: [nName]
                    visible: bubblePluginAdvanced.currentMode === "Multi"
                    source: getBubbleSVG(bubblePluginAdvanced.multiMap[nName] || "#00ffff")
                    alpha: 0.7
                    entryEffect: ImageParticle.Fade
                }

                Wander { system: bubbleSystem; groups: [nName]; pace: 150; xVariance: 60; enabled: bubblePluginAdvanced.currentMode === "Multi" }
            }
        }
    }
}