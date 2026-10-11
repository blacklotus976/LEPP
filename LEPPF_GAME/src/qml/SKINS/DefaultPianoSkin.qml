import QtQuick 6.5
import "../plugin_interfaces"

PianoSkinInterface {
    id: skinRoot

    // --- Interface Signatures ---
    pluginName: "Classic1 Ivory"

    // Visuals are automatically placed into the interface's keysContainer
    Row {
        id: whiteKeysRow; anchors.fill: parent
        Repeater {
            model: root.whiteKeys.length
            delegate: Rectangle {
                id: wKey;
                width: whiteKeysRow.width / root.whiteKeys.length; height: whiteKeysRow.height
                border.color: "black"; radius: 2;
                color: pressed ? "#ddd" : "white"

                property bool pressed: false
                property string note: root.whiteKeys[index]

                Component.onCompleted: skinRoot.keys[note] = wKey

                Text {
                    anchors.bottom: parent.bottom; anchors.bottomMargin: 5;
                    anchors.horizontalCenter: parent.horizontalCenter;
                    text: root.showLabels ? note : ""; color: "black"; font.pixelSize: 10
                }

                MouseArea {
                    anchors.fill: parent
                    onPressed: {
                        wKey.pressed = true;
                        root.broadcastNote(note, true);
                        if(backend) backend.note_on(note);
                    }
                    onReleased: {
                        wKey.pressed = false;
                        root.broadcastNote(note, false);
                        if(backend) backend.note_off(note);
                    }
                }
            }
        }
    }

    Repeater {
        model: root.blackKeys.length
        delegate: Rectangle {
            id: bKey;
            width: (whiteKeysRow.width / root.whiteKeys.length) * 0.7;
            height: whiteKeysRow.height * 0.6; z: 2; radius: 2
            color: pressed ? "#333" : "black";
            property bool pressed: false;
            property string note: root.blackKeys[index]

            Component.onCompleted: skinRoot.keys[note] = bKey

            x: {
                let blackMap = { "C#": "C", "D#": "D", "F#": "F", "G#": "G", "A#": "A" }
                let noteName = note.includes("#") ? note.slice(0,2) : note.slice(0,1)
                let leftWhite = blackMap[noteName] + note.slice(noteName.length)
                let idx = root.whiteKeys.indexOf(leftWhite)
                return idx >= 0 ? (idx + 1) * whiteKeysRow.width / root.whiteKeys.length - width / 2 : 0
            }

            MouseArea {
                anchors.fill: parent
                onPressed: {
                    bKey.pressed = true;
                    root.broadcastNote(note, true);
                    if(backend) backend.note_on(note);
                }
                onReleased: {
                    bKey.pressed = false;
                    root.broadcastNote(note, false);
                    if(backend) backend.note_off(note);
                }
            }
        }
    }
}