// ../plugin_interfaces/PianoSkinInterface.qml
import QtQuick 6.5

Item {
    id: interfaceRoot
    anchors.fill: parent

    // --- SIGNATURES (The Contract) ---
    property string interfaceType: "PianoSkin"
    property string category: ""
    property string pluginName: "Abstract Template"
    property var keys: ({}) // This will hold the references to key objects
    property bool showSettings: false
    // --- THE FIX: DEFAULT PROPERTY ALIAS ---
    // Any Item/Row/Repeater declared in the child skin will land inside keysContainer
    default property alias content: keysContainer.data

    // --- REQUIRED API ---
    // The main app calls this. Child skins don't need to rewrite this
    // unless they have a very special custom note logic.
    function onNoteEvent(note, isPressed) {
        if (keys[note]) {
            keys[note].pressed = isPressed
        }
    }

    // This is a placeholder that child skins WILL overwrite
    function showSettings() {
        console.log("No settings defined for " + pluginName);
    }

    // This is the implementation section where skin visuals live
    Item {
        id: keysContainer
        anchors.fill: parent
    }
}