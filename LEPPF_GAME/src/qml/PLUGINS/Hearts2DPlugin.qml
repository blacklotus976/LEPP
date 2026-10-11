import QtQuick 6.5
import QtQuick.Particles 2.15
import "../PLUGIN_INTERFACES"

Plugin2DInterface {
    id: heartPlugin
    pluginName: "Heart Burst"

    // Use a basic property for tracking to ensure reactivity
    property var activeStates: ({})

    function onNoteEvent(note, isPressed) {
        let temp = activeStates;
        temp[note] = isPressed;
        activeStates = temp;
        // Forced update for the Repeater
        activeStatesChanged();
    }

    // Rectangle {
    //     anchors.fill: parent
    //     color: "#1a000d"
    //     z: -1 // Behind particles
    // }

    ParticleSystem {
        id: heartSystem
        anchors.fill: parent
        running: true

        // // --- THE RENDER KICKSTART ---
        // // This forces the particle engine to stay awake inside the Loader
        // Timer {
        //     interval: 16; running: true; repeat: true
        //     onTriggered: heartSystem.advance(16)
        // }

        ImageParticle {
            system: heartSystem
            source: "data:image/svg+xml;utf8,<svg width='100' height='100' xmlns='http://www.w3.org/2000/svg'><path d='M50 85 C30 70 5 50 5 30 C5 15 15 5 30 5 C40 5 45 10 50 15 C55 10 60 5 70 5 C85 5 95 15 95 30 C95 50 70 70 50 85 Z' fill='%23ff66b2' stroke='white' stroke-width='2' fill-opacity='0.8' /><circle cx='35' cy='25' r='5' fill='white' fill-opacity='0.4' /></svg>"
            alpha: 0.6
            entryEffect: ImageParticle.Scale
        }

        Wander { system: heartSystem; pace: 150; xVariance: 60 }

        Repeater {
            model: keys ? Object.keys(keys) : []

            Item {
                id: keyProxy
                property string noteName: modelData
                property var keyObj: keys[noteName]

                // Direct binding to the states map
                property bool pressed: heartPlugin.activeStates[noteName] || false

                x: keyObj ? heartPlugin.mapFromItem(keyObj, keyObj.width / 2, 0).x : 0
                y: heartPlugin.height - 5

                Emitter {
                    system: heartSystem
                    // Feb 2nd fix: Ensure particles spawn even on quick taps
                    enabled: parent.pressed
                    emitRate: 60
                    lifeSpan: 2000
                    size: 25; endSize: 45

                    velocity: AngleDirection {
                        angle: 270; angleVariation: 20
                        // Using maxHeight for calibration as requested
                        magnitude: 200 * maxHeight
                    }
                }
            }
        }
    }
}