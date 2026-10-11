// ../skins/ProCustomColors.qml
import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtQuick.Dialogs 6.5
import "../plugin_interfaces"

PianoSkinInterface {
    id: skinRoot

    // --- SIGNATURES ---
    pluginName: "Pro Custom Colors"
    category: 'special;'
    // --- LOCAL SKIN PROPERTIES ---
    property color whiteKeyBase: "#ffffff"
    property color blackKeyBase: "#000000"

    // --- INTERFACE OVERRIDES ---
    function showSettings() { settingsPopup.open(); }

    // --- SETTINGS UI ---
    Popup {
        id: settingsPopup
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 250; height: 180; modal: true; focus: true
        background: Rectangle { color: "#1a1a1a"; border.color: "#00ffff"; radius: 10 }

        ColumnLayout {
            anchors.fill: parent; anchors.margins: 15; spacing: 10
            Label { text: "SKIN COLORS"; color: "#00ffff"; font.bold: true; Layout.alignment: Qt.AlignHCenter }
            Button { text: "White Keys Color"; Layout.fillWidth: true; onClicked: wDia.open() }
            Button { text: "Black Keys Color"; Layout.fillWidth: true; onClicked: bDia.open() }
            Button { text: "Close"; Layout.fillWidth: true; onClicked: settingsPopup.close() }
        }
    }

    ColorDialog { id: wDia; title: "White Keys"; onAccepted: whiteKeyBase = selectedColor }
    ColorDialog { id: bDia; title: "Black Keys"; onAccepted: blackKeyBase = selectedColor }

    // --- VISUALS (Automatically injected into keysContainer) ---

    // 1. WHITE KEYS
    Row {
        id: whiteRow; anchors.fill: parent
        Repeater {
            model: root.whiteKeys.length
            delegate: Rectangle {
                id: wKey
                width: whiteRow.width / root.whiteKeys.length; height: whiteRow.height
                border.color: "#333"; radius: 2
                color: pressed ? Qt.darker(whiteKeyBase, 1.3) : whiteKeyBase

                property bool pressed: false
                property string note: root.whiteKeys[index]

                // CRITICAL: Register this key with the interface
                Component.onCompleted: skinRoot.keys[note] = wKey

                MouseArea {
                    anchors.fill: parent
                    onPressed: { wKey.pressed = true; root.broadcastNote(note, true); if(backend) backend.note_on(note); }
                    onReleased: { wKey.pressed = false; root.broadcastNote(note, false); if(backend) backend.note_off(note); }
                }
            }
        }
    }

    // 2. BLACK KEYS
    Repeater {
        model: root.blackKeys.length
        delegate: Rectangle {
            id: bKey
            width: (whiteRow.width / root.whiteKeys.length) * 0.75
            height: whiteRow.height * 0.62
            z: 2; radius: 2; border.color: "#444"
            color: pressed ? Qt.lighter(blackKeyBase, 2.5) : blackKeyBase

            property bool pressed: false
            property string note: root.blackKeys[index]

            // CRITICAL: Register this key with the interface
            Component.onCompleted: skinRoot.keys[note] = bKey

            x: {
                let blackMap = { "C#": "C", "D#": "D", "F#": "F", "G#": "G", "A#": "A" }
                let noteName = note.includes("#") ? note.slice(0,2) : note.slice(0,1)
                let leftWhite = blackMap[noteName] + note.slice(noteName.length)
                let idx = root.whiteKeys.indexOf(leftWhite)
                return idx >= 0 ? (idx + 1) * (whiteRow.width / root.whiteKeys.length) - (width / 2) : 0
            }

            MouseArea {
                anchors.fill: parent
                onPressed: { bKey.pressed = true; root.broadcastNote(note, true); if(backend) backend.note_on(note); }
                onReleased: { bKey.pressed = false; root.broadcastNote(note, false); if(backend) backend.note_off(note); }
            }
        }
    }
}