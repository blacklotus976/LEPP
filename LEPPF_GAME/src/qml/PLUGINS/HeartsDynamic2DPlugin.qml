import QtQuick 6.5
import QtQuick.Particles 2.15
import QtQuick.Dialogs 6.5
import "../PLUGIN_INTERFACES"

Plugin2DInterface {
    id: heartPluginAdvanced
    pluginName: "Heart Burst Advanced"

    property var activeStates: ({})
    property string currentMode: "Single"
    property color selectedColor: "#ff66b2"
    property color burstColor: "#ff66b2"
    property var multiMap: ({})
    property string targetNote: ""

    function onNoteEvent(note, isPressed) {
        if (isPressed && currentMode === "Random Same") {
            burstColor = Qt.rgba(Math.random(), Math.random(), Math.random(), 1);
        }
        let temp = activeStates;
        temp[note] = isPressed;
        activeStates = temp;
        activeStatesChanged();
    }

    ColorDialog {
        id: customPicker
        title: "Select Heart Color"
        onAccepted: {
            if (targetNote === "") {
                heartPluginAdvanced.selectedColor = selectedColor
            } else {
                let map = multiMap;
                map[targetNote] = selectedColor;
                multiMap = map;
                multiMapChanged();
            }
        }
    }

    // Rectangle {
    //     anchors.fill: parent
    //     color: "#1a000d"
    //     z: -1
    // 2. THE UI LAYER (Top Layer)
    Item {
        id: uiContainer
        anchors.fill: parent
        z: 1 // Sits above the backgroundSystem (z: -10) but below particles (z: default)


        // Settings Icon
        Rectangle {
            id: settingsBtn
            anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 15
            width: 30; height: 30; radius: 15; color: "#44ffffff"
            opacity: btnMouse.containsMouse ? 1.0 : 0.1
            visible: !menuBox.visible
            Text { text: "⚙"; anchors.centerIn: parent; color: "white"; font.pixelSize: 16 }
            MouseArea { id: btnMouse; anchors.fill: parent; hoverEnabled: true; onClicked: menuBox.visible = true }
        }

        // Secret Menu
        Rectangle {
            id: menuBox
            anchors.centerIn: parent
            width: 380; height: 500; color: "#111"; border.color: "#ff66b2"; radius: 12
            visible: false; z: 100

            Column {
                anchors.fill: parent; anchors.margins: 20; spacing: 15
                Text { text: "HEART BURST SETTINGS"; color: "#ff66b2"; font.bold: true; font.pixelSize: 18 }

                Grid {
                    columns: 2; spacing: 8; width: parent.width
                    Repeater {
                        model: ["Single", "Random Same", "Random Random", "Multi"]
                        Rectangle {
                            width: 165; height: 35; radius: 6
                            color: heartPluginAdvanced.currentMode === modelData ? "#ff66b2" : "#222"
                            Text { text: modelData; anchors.centerIn: parent; color: "white"; font.pixelSize: 11 }
                            MouseArea { anchors.fill: parent; onClicked: heartPluginAdvanced.currentMode = modelData }
                        }
                    }
                }

                Rectangle {
                    width: parent.width; height: 260; color: "#000"; radius: 8; clip: true

                    // SINGLE MODE UI
                    Row {
                        anchors.centerIn: parent; spacing: 12; visible: heartPluginAdvanced.currentMode === "Single"
                        Repeater {
                            model: ["#ff66b2", "#00ffff", "#ffcc00", "#ffffff", "#00ff00", "custom"]
                            Rectangle {
                                id: singleColItem
                                readonly property string cVal: modelData
                                width: 35; height: 35; radius: 18
                                color: cVal === "custom" ? "#333" : cVal
                                border.width: (heartPluginAdvanced.selectedColor == color) ? 3 : 1
                                border.color: "white"
                                Rectangle { anchors.fill: parent; radius: 20; anchors.margins: -4; color: "transparent"; border.color: "#ff66b2"; border.width: 2; visible: heartPluginAdvanced.selectedColor == parent.color }
                                Text { text: "✎"; visible: cVal === "custom"; anchors.centerIn: parent; color: "white" }
                                MouseArea {
                                    anchors.fill: parent
                                    onClicked: {
                                        if (singleColItem.cVal === "custom") { targetNote = ""; customPicker.open(); }
                                        else { heartPluginAdvanced.selectedColor = singleColItem.cVal; }
                                    }
                                }
                            }
                        }
                    }

                    // MULTI MODE UI
                    Flickable {
                        anchors.fill: parent; contentHeight: multiCol.height; visible: heartPluginAdvanced.currentMode === "Multi"
                        Column {
                            id: multiCol; width: parent.width; spacing: 10; anchors.margins: 10
                            Repeater {
                                model: keys ? Object.keys(keys).sort((a,b) => keys[a].x - keys[b].x) : []
                                Row {
                                    id: noteRow
                                    readonly property string thisNote: modelData
                                    spacing: 10; width: 340; height: 30
                                    Text { text: noteRow.thisNote; color: "#ff66b2"; width: 45; font.bold: true; anchors.verticalCenter: parent.verticalCenter }
                                    Row {
                                        spacing: 8
                                        Repeater {
                                            model: ["#ff66b2", "#00ffff", "#ffcc00", "#ffffff", "custom"]
                                            Rectangle {
                                                id: multiColItem
                                                readonly property string mcVal: modelData
                                                width: 24; height: 24; radius: 12
                                                color: mcVal === "custom" ? "#333" : mcVal
                                                property bool isSelected: (heartPluginAdvanced.multiMap[noteRow.thisNote] || "#ff66b2") == color
                                                border.width: isSelected ? 2 : 1
                                                border.color: isSelected ? "white" : "#444"
                                                Rectangle { anchors.fill: parent; radius: 14; anchors.margins: -3; color: "transparent"; border.color: "#00ffff"; border.width: 2; visible: parent.isSelected }
                                                Text { text: "+"; visible: mcVal === "custom"; anchors.centerIn: parent; color: "white"; font.pixelSize: 10 }
                                                MouseArea {
                                                    anchors.fill: parent
                                                    onClicked: {
                                                        if (multiColItem.mcVal === "custom") { targetNote = noteRow.thisNote; customPicker.open(); }
                                                        else {
                                                            let map = heartPluginAdvanced.multiMap;
                                                            map[noteRow.thisNote] = multiColItem.mcVal;
                                                            heartPluginAdvanced.multiMap = map;
                                                            heartPluginAdvanced.multiMapChanged();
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
                    width: parent.width; height: 45; radius: 8; color: "#ff66b2"
                    Text { text: "CLOSE"; anchors.centerIn: parent; color: "white"; font.bold: true }
                    MouseArea { anchors.fill: parent; onClicked: menuBox.visible = false }
                }
            }
        }
    }

    // --- Particle System Fixes ---
    ParticleSystem {
        id: heartSystem
        anchors.fill: parent
        running: true
        clip: true // Prevents rendering outside the plugin bounds (stops jitter bleed)

        ImageParticle {
            system: heartSystem
            groups: ["global"]
            source: "data:image/svg+xml;utf8,<svg width='100' height='100' xmlns='http://www.w3.org/2000/svg'><path d='M50 85 C30 70 5 50 5 30 C5 15 15 5 30 5 C40 5 45 10 50 15 C55 10 60 5 70 5 C85 5 95 15 95 30 C95 50 70 70 50 85 Z' fill='%23ff66b2' stroke='white' stroke-width='2' fill-opacity='0.8' /><circle cx='35' cy='25' r='5' fill='white' fill-opacity='0.4' /></svg>"
            alpha: 0.6
            entryEffect: ImageParticle.Scale
            color: currentMode === "Single" ? selectedColor : (currentMode === "Random Same" ? burstColor : "white")
            colorVariation: currentMode === "Random Random" ? 1.0 : 0.0
            visible: currentMode !== "Multi" // Hide global particle when in Multi to save resources
        }

        Wander { system: heartSystem; groups: ["global"]; pace: 150; xVariance: 60 }

        Repeater {
            model: keys ? Object.keys(keys) : []
            Item {
                readonly property string nName: modelData
                readonly property var kObj: keys[nName]
                readonly property bool isPrsd: heartPluginAdvanced.activeStates[nName] || false

                x: kObj ? heartPluginAdvanced.mapFromItem(kObj, kObj.width / 2, 0).x : 0
                y: heartPluginAdvanced.height - 5

                Emitter {
                    system: heartSystem
                    enabled: isPrsd
                    emitRate: 60; lifeSpan: 2000
                    size: 25; sizeVariation: 5; endSize: 45 // Added variation to smooth out visuals
                    group: (heartPluginAdvanced.currentMode === "Multi") ? nName : "global"
                    velocity: AngleDirection {
                        angle: 270; angleVariation: 20
                        // Calibration check: 200 is the max safe speed for current height
                        magnitude: 200 * maxHeight
                    }
                }

                ImageParticle {
                    system: heartSystem
                    groups: [nName]
                    visible: heartPluginAdvanced.currentMode === "Multi"
                    color: heartPluginAdvanced.multiMap[nName] || "#ff66b2"
                    // Multi uses white fill so it tints correctly
                    source: "data:image/svg+xml;utf8,<svg width='100' height='100' xmlns='http://www.w3.org/2000/svg'><path d='M50 85 C30 70 5 50 5 30 C5 15 15 5 30 5 C40 5 45 10 50 15 C55 10 60 5 70 5 C85 5 95 15 95 30 C95 50 70 70 50 85 Z' fill='white' stroke='white' stroke-width='2' fill-opacity='0.8' /><circle cx='35' cy='25' r='5' fill='white' fill-opacity='0.4' /></svg>"
                }

                // Per-note wanderer to keep them moving smoothly in Multi mode
                Wander { system: heartSystem; groups: [nName]; pace: 150; xVariance: 60; enabled: heartPluginAdvanced.currentMode === "Multi" }
            }
        }
    }
}