// import QtQuick 6.5
// import "../plugin_interfaces"
//
// Plugin2DInterface {
//     id: gridPlugin
//     pluginName: "Grid Reference"
//
//     // The grid configuration
//     property int lines: 10
//
//     Rectangle {
//         anchors.fill: parent
//         color: "black"
//
//         // Horizontal Lines
//         Repeater {
//             model: gridPlugin.lines
//             Rectangle {
//                 width: parent.width; height: 1
//                 y: (parent.height / gridPlugin.lines) * index
//                 color: "white"
//                 opacity: 0.5
//             }
//         }
//
//         // Vertical Lines
//         Repeater {
//             model: gridPlugin.lines
//             Rectangle {
//                 width: 1; height: parent.height
//                 x: (parent.width / gridPlugin.lines) * index
//                 color: "white"
//                 opacity: 0.5
//             }
//         }
//     }
//
//     // Required for the interface
//     function onNoteEvent(note, isPressed) { }
// }

import QtQuick 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: gridPlugin
    pluginName: "Grid Reference"
    bgColor: "transparent"
    // The fixed size of each perfect square in pixels
    property int gridSize: 100

    Rectangle {
        anchors.fill: parent
        color: "transparent" // FIX 1: Transparent background so it stacks perfectly!

        // Horizontal Lines (Y-axis)
        Repeater {
            // Math: Screen Height / Square Size = Number of lines needed
            model: Math.ceil(parent.height / gridPlugin.gridSize) + 1
            Rectangle {
                width: parent.width; height: 1
                y: index * gridPlugin.gridSize
                color: "white"
                opacity: 0.3
            }
        }

        // Vertical Lines (X-axis)
        Repeater {
            // Math: Screen Width / Square Size = Number of lines needed
            model: Math.ceil(parent.width / gridPlugin.gridSize) + 1
            Rectangle {
                width: 1; height: parent.height
                x: index * gridPlugin.gridSize
                color: "white"
                opacity: 0.3
            }
        }
    }

    // Required for the interface
    function onNoteEvent(note, isPressed) { }
}