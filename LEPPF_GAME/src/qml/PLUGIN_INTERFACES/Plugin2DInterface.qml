// BasePlugin.qml
import QtQuick 6.5
import QtQuick.Dialogs 6.5
import QtQuick.Layouts 6.5
import QtQuick.Effects 6.5

Item {
    id: pluginRoot
    anchors.fill: parent


    // --- SIGNATURES ---
    readonly property string interfaceType: "2D"
    property bool isTraining: false
    property string pluginName: "Undefined Plugin"
    property real maxHeight: 0.8
    property var keys: ({})
    property bool suppressNonVital: false
    property color bgColor: "#ff000d11"




    function onNoteEvent(note, isPressed) {}

    // ========================================================
    // THE MASTER FIX: THE DICTIONARY INTERCEPTOR
    // ========================================================

    // When Main.qml tries to hand us dead C++ objects from the unloaded 2D skin,
    // we instantly convert them into pure Strings. This completely destroys the
    // C++ TypeError crash at its source!
    onKeysChanged: {
        let firstKey = Object.keys(keys)[0];
        if (firstKey && typeof keys[firstKey] !== "string") {
            console.log("[BasePlugin DEBUG] Intercepted dead C++ objects. Converting to pure strings.");
            let safeMap = {};
            for (let k in keys) {
                safeMap[k] = k; // Map "C4" to the string "C4"
            }
            keys = safeMap;
        }
    }

    // We overwrite mapFromItem universally. Pure, unbreakable math.
    function mapFromItem(item, px, py) {
        let targetNote = "";

        // Because we intercepted the dictionary, `item` is now just a string like "C4"!
        if (typeof item === "string") targetNote = item;
        else if (item && item.note !== undefined) targetNote = item.note;
        else if (item && item.noteName !== undefined) targetNote = item.noteName;

        let safeY = (typeof py === "number" && !isNaN(py)) ? py : 0;

        if (!targetNote || typeof root === "undefined" || !root.whiteKeys || root.whiteKeys.length === 0) {
            return { x: 0, y: safeY };
        }

        let totalWhite = root.whiteKeys.length;
        let whiteKeyWidth = pluginRoot.width / totalWhite;
        let isBlack = targetNote.includes("#");

        let leftX = 0;
        let assumedWidth = 0;

        if (!isBlack) {
            let wIdx = root.whiteKeys.indexOf(targetNote);
            if (wIdx >= 0) leftX = wIdx * whiteKeyWidth;
            assumedWidth = whiteKeyWidth;
        } else {
            let blackMap = { "C#": "C", "D#": "D", "F#": "F", "G#": "G", "A#": "A" };
            let baseNote = targetNote.slice(0, 2);
            let leftWhite = blackMap[baseNote] + targetNote.slice(2);
            let wIdx = root.whiteKeys.indexOf(leftWhite);

            assumedWidth = whiteKeyWidth * 0.7;
            if (wIdx >= 0) {
                leftX = ((wIdx + 1) * whiteKeyWidth) - (assumedWidth / 2);
            }
        }

        // Catch the Bubbles Math Error:
        // Bubbles tries to do `keyObj.width / 2`. Because keyObj is now a String,
        // string.width evaluates to undefined, causing px to equal NaN!
        // We catch the NaN and automatically force it to the perfect center of the key!
        let finalX = leftX;
        if (typeof px === "number" && !isNaN(px)) {
            finalX += px;
        } else {
            finalX += (assumedWidth / 2); // Auto-center fallback
        }

        return { x: finalX, y: safeY };
    }
    // ========================================================

    // --- OVERWRITEABLE BACKGROUND SYSTEM ---
    // Users can access this via its ID: backgroundSystem
    Item {
        id: backgroundSystem
        anchors.fill: parent
        z: -10 // Sits behind particles

        property string bgMode: "none"
        property var bgSources: []
        property int currentIndex: 0  // <--- ADD THIS LINE HERE

        // 1. THE DEFAULT BLACK / TINT
        Rectangle {
            id: colorOverlay
            anchors.fill: parent
            // Default is solid black. If a photo is picked, it becomes a 70% tint.
            // color: backgroundSystem.bgMode === "none" ? "#ff000d11" : "#b3000d11"
            color: backgroundSystem.bgMode === "none" ? pluginRoot.bgColor : "#b3000d11"
            z: 1
        }

        // 2. THE MEDIA LAYER
        AnimatedImage {
            id: mediaDisplay
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            // Only visible if a mode is selected
            visible: backgroundSystem.bgMode !== "none"
            source: backgroundSystem.bgSources.length > 0 ? backgroundSystem.bgSources[backgroundSystem.currentIndex] : ""

            // This replaces the 'animated: true' error
            playing: backgroundSystem.bgMode !== "none"
            z: 0
        }

        // 3. THE UI (Top Left - Faded)
        Item {
            id: bgUiLayer
            width: 150; height: 180; z: 100

            Rectangle {
                id: bgToggleBtn
                visible: !root.suppressNonVital
                width: 26; height: 26; x: 10; y: 10; radius: 5
                color: bgMouse.containsMouse ? "#44ffffff" : "#11ffffff"
                opacity: bgMouse.containsMouse ? 1.0 : 0.2
                Text { text: "🖼"; color: "white"; anchors.centerIn: parent; font.pixelSize: 12 }
                MouseArea {
                    id: bgMouse; anchors.fill: parent; hoverEnabled: true
                    onClicked: bgMenu.visible = !bgMenu.visible
                }
            }

            Rectangle {
                id: bgMenu
                visible: false; x: 10; y: 42; width: 110; height: 110
                color: "#f0111111"; radius: 6; border.color: "#33ffffff"
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: 5
                    Repeater {
                        model: ["None", "Single", "Slideshow", "Video/Gif"]
                        Rectangle {
                            Layout.fillWidth: true; Layout.preferredHeight: 22; color: "transparent"
                            Text {
                                text: modelData; color: "white"; font.pixelSize: 10; anchors.centerIn: parent
                                opacity: optMouse.containsMouse ? 1.0 : 0.6
                            }
                            MouseArea {
                                id: optMouse; anchors.fill: parent; hoverEnabled: true
                                onClicked: {
                                    backgroundSystem.bgMode = modelData.toLowerCase();
                                    if (modelData !== "None") bgPicker.open();
                                    else backgroundSystem.bgSources = [];
                                    bgMenu.visible = false;
                                }
                            }
                        }
                    }
                }
            }
        }

        // LOGIC
        FileDialog {
            id: bgPicker
            title: "Select Background Media"
            fileMode: backgroundSystem.bgMode === "slideshow" ? FileDialog.OpenFiles : FileDialog.OpenFile
            nameFilters: ["Media files (*.jpg *.png *.jpeg *.gif *.mp4)"]
            onAccepted: { backgroundSystem.bgSources = selectedFiles; backgroundSystem.currentIndex = 0 }
        }

        Timer {
            interval: 5000; repeat: true
            running: backgroundSystem.bgMode === "slideshow" && backgroundSystem.bgSources.length > 1
            onTriggered: backgroundSystem.currentIndex = (backgroundSystem.currentIndex + 1) % backgroundSystem.bgSources.length
        }
    }



}