import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtQuick.Dialogs 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: volumetricGod
    pluginName: "Volumetric Fire BG"

    property var activeStates: ({})
    property bool bgEnabled: true
    property color bgThemeColor: "#ff4500"
    property real bgOpacity: 0.8
    property int bgHeight: 70

    function onNoteEvent(note, isPressed) {
        let temp = activeStates;
        temp[note] = isPressed;
        activeStates = temp;
        activeStatesChanged();
    }

    ColorDialog {
        id: bgColorPicker
        title: "Select Fire Color"
        selectedColor: volumetricGod.bgThemeColor
        onAccepted: volumetricGod.bgThemeColor = selectedColor
    }

    Rectangle {
        anchors.fill: parent
        color: "black"

        ShaderEffect {
    id: bgLayer
    anchors.fill: parent
    visible: bgEnabled
    opacity: volumetricGod.bgOpacity

    // Bindings
    property real time: 0
    property real limitY: volumetricGod.bgHeight / 100.0
    property real seed: 15.5 // Can be randomized on start
    property real magnitude: 2.5
    property real lacunarity: 3.0
    property real gain: 0.6
    // Change this line:


    // Source the fire texture you just installed
    property variant fireTex: Image {
        source: "fire.png"
        fillMode: Image.Tile // This is key for seamless horizontal stretching
        horizontalAlignment: Image.AlignCenter
        verticalAlignment: Image.AlignTop
        // Adding this ensures the texture doesn't have a border seam
        mipmap: true
    }
    property vector3d fireColor: Qt.vector3d(volumetricGod.bgThemeColor.r, volumetricGod.bgThemeColor.g, volumetricGod.bgThemeColor.b)

    fragmentShader: "VolumetricFire.frag.qsb"

    NumberAnimation on time { from: 0; to: 1000; duration: 250000; loops: Animation.Infinite }
}
    }

    // --- SETTINGS MENU ---
    Item {
        anchors.fill: parent; z: 10
        Rectangle {
            id: menuContent
            anchors.centerIn: parent
            width: 250; height: 350; color: "#cc000000"; radius: 10; visible: false
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 15; spacing: 10
                Label { text: "VOLUMETRIC CONFIG"; color: "white"; font.bold: true; Layout.alignment: Qt.AlignHCenter }

                Button { text: "BG: " + (bgEnabled ? "ON" : "OFF"); Layout.fillWidth: true; onClicked: bgEnabled = !bgEnabled }

                Label { text: "Safety Max Height: " + bgHeight + "%"; color: "white"; font.pixelSize: 10 }
                Slider { from: 5; to: 100; value: bgHeight; Layout.fillWidth: true; onMoved: bgHeight = value }

                Label { text: "Opacity: " + Math.round(bgOpacity * 100) + "%"; color: "white"; font.pixelSize: 10 }
                Slider { from: 0; to: 1.0; value: bgOpacity; Layout.fillWidth: true; onMoved: bgOpacity = value }

                Button {
                    Layout.fillWidth: true
                    contentItem: Row {
                        spacing: 10; anchors.centerIn: parent
                        Rectangle { width: 16; height: 16; radius: 8; color: bgThemeColor; border.color: "white" }
                        Text { text: "Change Color"; color: "white" }
                    }
                    onClicked: bgColorPicker.open()
                }

                Button { text: "CLOSE"; Layout.fillWidth: true; onClicked: menuContent.visible = false }
            }
        }
        Rectangle {
            anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 10
            width: 30; height: 30; radius: 4; color: "#44ffffff"
            Text { text: "⚙"; color: "white"; anchors.centerIn: parent }
            MouseArea { anchors.fill: parent; onClicked: menuContent.visible = !menuContent.visible }
        }
    }
}