import QtQuick 6.5
import QtQuick.Particles 2.15
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: bubblePlugin
    pluginName: "Bubble Spam!"

    // --- State Management ---
    property var activeStates: ({})
    property color bubbleColor: "#add8e6"
    bgColor: "transparent"
    property real flowIntensity: 1.0 // Multiplier for spawn rate

    function onNoteEvent(note, isPressed) {
        let temp = activeStates;
        temp[note] = isPressed;
        activeStates = temp;
        activeStatesChanged();
    }

    // Rectangle {
    //     anchors.fill: parent
    //     color: "#000d11"
    //     z: -1
    // }

    ParticleSystem {
        id: bubbleSystem

        anchors.fill: parent

        ImageParticle {
            system: bubbleSystem
            // SVG source updated to use the dynamic bubbleColor
            source: "data:image/svg+xml;utf8,
                <svg width='100' height='100' xmlns='http://www.w3.org/2000/svg'>
                    <defs>
                        <radialGradient id='grad' cx='50%' cy='50%' r='50%' fx='35%' fy='35%'>
                            <stop offset='0%' style='stop-color:white; stop-opacity:0.4' />
                            <stop offset='80%' style='stop-color:" + bubbleColor + "; stop-opacity:0.2' />
                            <stop offset='100%' style='stop-color:white; stop-opacity:0.6' />
                        </radialGradient>
                    </defs>
                    <circle cx='50' cy='50' r='45' fill='url(%23grad)' stroke='white' stroke-width='2' />
                    <circle cx='35' cy='35' r='8' fill='white' fill-opacity='0.5' />
                </svg>"
            alpha: 0.5
            entryEffect: ImageParticle.Fade
        }

        Wander { system: bubbleSystem; pace: 200; xVariance: 50 }

        Repeater {
            model: keys ? Object.keys(keys) : []

            Item {
                id: emitterProxy
                property string noteName: modelData
                property var keyObj: keys[noteName]
                property bool isDown: bubblePlugin.activeStates[noteName] || false

                // Mapping coordinate system from Piano to Workspace
                x: keyObj ? bubblePlugin.mapFromItem(keyObj, keyObj.width / 2, 0).x : 0
                y: bubblePlugin.height - 5

                // Math: Hold time intensity ramp
                // We use a simple property animation to simulate "boiling" build-up
                property real holdRamp: 0.0
                NumberAnimation on holdRamp {
                    running: emitterProxy.isDown; from: 0.2; to: 1.0; duration: 2000
                }
                NumberAnimation on holdRamp {
                    running: !emitterProxy.isDown; to: 0; duration: 300
                }

                Emitter {
                    system: bubbleSystem
                    enabled: emitterProxy.holdRamp > 0.05
                    // Math: Base rate (30) * UI Intensity * The Hold Ramp
                    emitRate: 30 * bubblePlugin.flowIntensity * emitterProxy.holdRamp
                    lifeSpan: 2500
                    size: 15; endSize: 45

                    velocity: AngleDirection {
                        angle: 270; angleVariation: 15
                        magnitude: 150 * (maxHeight || 0.7)
                    }
                }
            }
        }
    }

    // --- SECRET MENU (Top Right) ---
    Item {
        anchors.top: parent.top
        anchors.right: parent.right
        width: 220; height: 150
        z: 10

        Rectangle {
            id: menuContent
            anchors.fill: parent
            color: "#cc000000"
            radius: 8
            visible: false
            border.color: "#00ffff"
            border.width: 1

            ColumnLayout {
                anchors.fill: parent; anchors.margins: 12; spacing: 8
                Label { text: "AQUATIC CONFIG"; color: "#00ffff"; font.bold: true }


                RowLayout {
                    Label { text: "Flow"; color: "white" }
                    Slider {
                        from: 0.1; to: 3.0; value: 1.0
                        onValueChanged: bubblePlugin.flowIntensity = value
                    }
                }
                // THE WARNING NOTE
                Text {
                    text: "Raise at your own risk, it might lag depending on your CPU/GPU"
                    color: "#aaaaaa"
                    font.pixelSize: 9
                    font.italic: true
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                }
            }
        }

        // Toggle Button
        // Toggle Button
        Rectangle {
            anchors.top: parent.top
            anchors.right: parent.right
            width: 30; height: 30
            radius: 4

            // This makes it very faded (0.1) until you hover over it
            color: btnMouse.containsMouse ? "#44ffffff" : "#11ffffff"
            opacity: btnMouse.containsMouse ? 1.0 : 0.3

            Text {
                text: "⚙"
                color: "white"
                anchors.centerIn: parent
                // Fades the gear icon too
                opacity: 0.5
            }

            MouseArea {
                id: btnMouse
                anchors.fill: parent
                hoverEnabled: true // Required for the color change to work
                onClicked: menuContent.visible = !menuContent.visible
            }
        }
    }
}