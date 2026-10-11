import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Window 6.5
import Qt.labs.folderlistmodel 2.15
import QtQml.Models
import QtQuick.Layouts
import QtQuick.Dialogs
// import QtMultimedia 6.5 -- removed: this Qt kit (msvc2022_64) doesn't have
// QtMultimedia installed, and it's a top-level import here so leaving it in
// fails the ENTIRE file's load, not just the recording feature. See the
// recording-removal comment near startRecording()/stopRecording() below.


ApplicationWindow {
    id: root
    width: 1800
    height: 900
    title: "LEPP Piano | Modular Workspace"
    visible: true
    color: "#111"

    // --- State Properties ---
    property bool lockResizer: false
    property bool captureIncludesPiano: false
    property var config: ({})
    property var whiteKeys: []
    property var blackKeys: []
    property var keyMap: ({})
    property bool showLabels: true
    property var keyRects: ({})
    property int nextAreaId: 2 // For unique naming
    property var activePlugins: []

    // --- Schema & Plugin Storage ---
    property var interfaceRules: ({})
    property var validPlugins: ({})
    property var categories: []
    property var pianoCategories: [] // Fixed syntax
    property bool interfacesLoaded: false

    property string pianoSkinSource: "skins/DefaultPianoSkin.qml" // Default file
    property var validSkins: ({})
    property Item activeSkinItem: null
    // Add this near your other property definitions
    property int currentShaderTargetIndex: -1

    property string gameMode: "freeplay"
    property bool   midiLoaded: false
    Connections {
        target: backend
        function onNoteEvent(noteName, isPressed) {
            broadcastNote(noteName, isPressed)
        }
        function onMidiLoadedChanged() {
            midiLoaded = backend.midiLoaded
        }
    }
    function rebalanceWorkspace() {
        let areaCount = workspaceModel.count;
        if (areaCount === 0) return;

        // 1. Calculate available space (Window Height - Piano Height - Headers/Margins)
        // We use root.height - 250 (piano) - 40 (toolbar)
        let availableHeight = root.height - pianoSection.height - 50;
        let equalHeight = availableHeight / areaCount;

        // 2. Apply this height to every item in the SplitView
        for (let i = 0; i < areaCount; i++) {
            let item = mainSplit.itemAt(i);
            if (item && item !== pianoSection) {
                item.SplitView.preferredHeight = equalHeight;
                item.SplitView.fillHeight = true; // Allow them to expand/contract together
            }
        }
    }




    property var shaderManifest: ({}) // Loaded from JSON
    property var availableShaders: [] // List of { file, isRegistered, data }
    property var activeShaderParams: ({}) // Temporary storage for current popup edits
    property var activeShaderManifest: ({}) // The full object from JSON for the selected shader

    Menu {
        id: shaderSelectionMenu
        property int targetIndex: -1

        // ---> ADD THIS BLOCK <---
        MenuItem {
            text: "❌ None (Clear Transformation)"
            onTriggered: {
                // FIX: Look at the root tracker, not the menu's empty property!
                workspaceModel.setProperty(root.currentShaderTargetIndex, "shaderFile", "");
                workspaceModel.setProperty(root.currentShaderTargetIndex, "shaderParams", {});
            }
        }
        MenuSeparator {}
        // ------------------------
        // Grouping logic
        Menu {
            title: "Registered"
            Repeater {
                model: availableShaders.filter(s => s.isRegistered)
                delegate: MenuItem {
                    text: modelData.data.name
                    onTriggered: {
                        activeShaderManifest = modelData.data
                        // Fix: Initialize activeShaderParams with defaults immediately
                        let defaults = {}
                        if (modelData.data.parameters) {
                            modelData.data.parameters.forEach(p => defaults[p.name] = p.default)
                        }
                        activeShaderParams = defaults

                        parameterPopup.stagedFile = modelData.data.file
                        parameterPopup.targetIndex = root.currentShaderTargetIndex
                        parameterPopup.open()
                    }
                }
            }
        }
        Menu {
            title: "Unregistered"
            Repeater {
                model: availableShaders.filter(s => !s.isRegistered)
                delegate: MenuItem {
                    text: modelData.file
                    onTriggered: {
                        // Use the root-level property for safety
                        unregisteredWarning.selectedFile = modelData.file
                        unregisteredWarning.targetIndex = root.currentShaderTargetIndex

                        // Clear params for unregistered shaders (they use defaults only)
                        workspaceModel.setProperty(root.currentShaderTargetIndex, "shaderParams", {})

                        unregisteredWarning.open()
                    }
                }
            }
        }
    }

    Popup {
        id: manageStackPopup
        width: 380; height: 350
        x: (root.width - width) / 2; y: (root.height - height) / 2
        modal: true
        background: Rectangle { color: "#1a1a1a"; border.color: "#00ffff"; radius: 8 }

        property int targetAreaIndex: -1
        ListModel { id: tempStackModel }

        function openFor(index) {
            targetAreaIndex = index;
            refreshList();
            open();
        }

        // Reads the model and reverses it so "Abovest" (Highest Z) is at the top of the UI list
        function getCombinedArrayReversed() {
            let area = workspaceModel.get(targetAreaIndex);
            let arr = [];
            for(let i = area.stackedPlugins.count - 1; i >= 0; i--) {
                arr.push({
                    name: area.stackedPlugins.get(i).name,
                    source: area.stackedPlugins.get(i).source,
                    settingsLocked: area.stackedPlugins.get(i).settingsLocked || false
                });
            }
            arr.push({name: area.pluginName, source: area.pluginSource, settingsLocked: area.settingsLocked || false});
            return arr;
        }

        function refreshList() {
            tempStackModel.clear();
            let arr = getCombinedArrayReversed();
            for(let i=0; i<arr.length; i++) tempStackModel.append(arr[i]);
        }

        // Saves the UI list back to the actual model, updating Z-layers instantly
        function saveCombinedArrayReversed(arr) {
            let area = workspaceModel.get(targetAreaIndex);
            let base = arr[arr.length - 1]; // Bottom of list is base

            workspaceModel.setProperty(targetAreaIndex, "pluginName", base.name);
            workspaceModel.setProperty(targetAreaIndex, "pluginSource", base.source);
            workspaceModel.setProperty(targetAreaIndex, "settingsLocked", base.settingsLocked);
            area.stackedPlugins.clear();

            for(let i = arr.length - 2; i >= 0; i--) {
                area.stackedPlugins.append({name: arr[i].name, source: arr[i].source, settingsLocked: arr[i].settingsLocked});
            }
            refreshList();
            if (area.stackedPlugins.count === 0) close(); // Revert to single mode!
        }

        ColumnLayout {
            anchors.fill: parent; anchors.margins: 10
            Label { text: "Manage Layers (Top is Front, Bottom is Back)"; color: "#00ffff"; font.bold: true }

            ListView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true; spacing: 5
                model: tempStackModel
                delegate: Rectangle {
                    width: parent.width; height: 40; color: "#333"; radius: 4
                    RowLayout {
                        anchors.fill: parent; anchors.margins: 5
                        Label { text: index === tempStackModel.count - 1 ? "Base" : "Lyr " + (tempStackModel.count - 1 - index); color: "#ffcc00"; font.bold: true; Layout.preferredWidth: 45 }
                        // Label { text: model.name; color: "white"; Layout.fillWidth: true; elide: Text.ElideRight }
                        Item {
                            Layout.fillWidth: true
                            height: 20
                            clip: true // Prevents text from spilling out of the bounds

                            Text {
                                id: nameText
                                text: model.name
                                color: "white"
                                anchors.verticalCenter: parent.verticalCenter

                                // This animation only runs if the text is wider than the container!
                                SequentialAnimation on x {
                                    loops: Animation.Infinite
                                    running: nameText.paintedWidth > parent.width

                                    PauseAnimation { duration: 1500 } // Wait before sliding
                                    NumberAnimation {
                                        from: 0
                                        to: parent.width - nameText.paintedWidth - 10 // Slide left
                                        duration: 2500
                                    }
                                    PauseAnimation { duration: 1000 } // Wait at the end
                                    NumberAnimation {
                                        to: 0 // Snap back
                                        duration: 500
                                    }
                                }
                            }
                        }
                        Button { text: "↑"; scale: 0.7; onClicked: {
                            if(index <= 0) return;
                            let arr = manageStackPopup.getCombinedArrayReversed();
                            let t = arr[index]; arr[index] = arr[index-1]; arr[index-1] = t;
                            manageStackPopup.saveCombinedArrayReversed(arr);
                        }}
                        Button { text: "↓"; scale: 0.7; onClicked: {
                            if(index >= tempStackModel.count - 1) return;
                            let arr = manageStackPopup.getCombinedArrayReversed();
                            let t = arr[index]; arr[index] = arr[index+1]; arr[index+1] = t;
                            manageStackPopup.saveCombinedArrayReversed(arr);
                        }}
                        Button {
                            text: model.settingsLocked ? "🔓" : "🔒"
                            scale: 0.7;
                            hoverEnabled: true
                            ToolTip.text: model.settingsLocked ? "Unlock Settings" : "Lock Settings"
                            onClicked: {
                                let arr = manageStackPopup.getCombinedArrayReversed();
                                arr[index].settingsLocked = !arr[index].settingsLocked;
                                manageStackPopup.saveCombinedArrayReversed(arr);
                            }
                        }
                        Button { text: "✕"; scale: 0.7; palette.buttonText: "red"; onClicked: {
                            let arr = manageStackPopup.getCombinedArrayReversed();
                            arr.splice(index, 1);
                            if (arr.length === 0) {
                                workspaceModel.setProperty(targetAreaIndex, "pluginName", "");
                                workspaceModel.setProperty(targetAreaIndex, "pluginSource", "");
                                workspaceModel.get(targetAreaIndex).stackedPlugins.clear();
                                manageStackPopup.close();
                            } else manageStackPopup.saveCombinedArrayReversed(arr);
                        }}
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Button {
                    text: "+ Add Another Layer"; palette.buttonText: "#00ffff"; Layout.fillWidth: true
                    onClicked: {
                        areaMenu.targetIndex = manageStackPopup.targetAreaIndex;
                        areaMenu.isStacking = true;
                        areaMenu.popup();
                    }
                }
                Button { text: "Close"; onClicked: manageStackPopup.close() }
            }
        }
    }

    // --- TASK A: PROFESSIONAL HARDWARE MONITOR ---
    // --- TASK A: PROFESSIONAL HARDWARE MONITOR ---
    Popup {
        id: loadMonitorPopup
        width: 400; height: 550
        x: (root.width - width) / 2; y: 60
        modal: false
        background: Rectangle { color: "#ea0a0a0a"; border.color: "#00ffff"; radius: 8; border.width: 1 }

        property real currentFps: 60.0
        property real frameDeltaMs: 16.6

        property string cpuName: "Scanning..."
        property string cpuLoad: "0%"
        property string ramLoad: "0 GB / 0 GB"
        property string capturedDeviceType: ""
        // -1 means "use the actual hardware value", anything else is the user's click
        property int sessionChoice: -1


        ListModel { id: gpuModel }

        FrameAnimation {
            id: frameTracker
            running: loadMonitorPopup.visible
            onTriggered: {
                let instantFps = 1.0 / frameTime;
                loadMonitorPopup.currentFps = (loadMonitorPopup.currentFps * 0.9) + (instantFps * 0.1);
                loadMonitorPopup.frameDeltaMs = frameTime * 1000;
            }
        }

        Timer {
            interval: 1000; repeat: true;
            running: loadMonitorPopup.visible && backend
            onTriggered: backend.requestSystemStats()
        }

        Connections {
            target: backend
            function onSystemStatsUpdated(statsJson) {
                let stats = JSON.parse(statsJson);
                loadMonitorPopup.cpuName = stats.cpu.name;
                loadMonitorPopup.cpuLoad = stats.cpu.load;
                loadMonitorPopup.ramLoad = stats.ram.load + " (" + stats.ram.percent + ")";

                if (gpuModel.count !== stats.gpus.length) {
                    gpuModel.clear();
                    for (let i = 0; i < stats.gpus.length; i++) gpuModel.append(stats.gpus[i]);
                } else {
                    for (let i = 0; i < stats.gpus.length; i++) {
                        gpuModel.setProperty(i, "load", stats.gpus[i].load);
                        gpuModel.setProperty(i, "temp", stats.gpus[i].temp);
                        gpuModel.setProperty(i, "vram", stats.gpus[i].vram);
                    }
                }
            }
        }

        // Mini-Popup for "Apply" Notification
        Popup {
            id: restartToast
            // FIX: Use math to center the X coordinate instead of anchors!
            x: (parent.width - width) / 2
            y: parent.height - 50
            width: 250; height: 35
            background: Rectangle { color: "#00ffff"; radius: 6 }
            Label { text: "Settings saved. Restart LEPP to apply."; color: "black"; font.bold: true; anchors.centerIn: parent }
            Timer { id: toastTimer; interval: 3000; onTriggered: restartToast.close() }
            function show() { open(); toastTimer.restart(); }
        }

        ColumnLayout {
            anchors.fill: parent; anchors.margins: 15; spacing: 10

            Label { text: "HARDWARE PROFILER"; color: "#00ffff"; font.bold: true; Layout.alignment: Qt.AlignHCenter }
            Rectangle { Layout.fillWidth: true; height: 1; color: "#333" }

            ScrollView {
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true; ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                ColumnLayout {
                    width: parent.width; spacing: 15

                    // 1. QML ENGINE
                    // 1. QML ENGINE
                    ColumnLayout {
                        Layout.fillWidth: true; spacing: 2
                        Label { text: "GUI & RENDER THREAD (QML)"; color: "#aaa"; font.pixelSize: 10; font.bold: true }
                        RowLayout {
                            Label { text: "Framerate:"; color: "white"; font.pixelSize: 12; Layout.fillWidth: true }
                            Label { text: Math.round(loadMonitorPopup.currentFps) + " FPS"; color: "#33ffbb"; font.bold: true; font.family: "Monospace" }
                        }
                        RowLayout {
                            Label { text: "Frame Time:"; color: "white"; font.pixelSize: 12; Layout.fillWidth: true }
                            Label { text: loadMonitorPopup.frameDeltaMs.toFixed(1) + " ms"; color: "#33ffbb"; font.bold: true; font.family: "Monospace" }
                        }

                        // ---> NEW: SHOW THE ACTIVE QT GRAPHICS DEVICE <---
                        Rectangle { Layout.fillWidth: true; height: 1; color: "#222"; Layout.topMargin: 4; Layout.bottomMargin: 4 }
                        RowLayout {
                            Label { text: "Active Renderer:"; color: "#aaa"; font.pixelSize: 11; Layout.fillWidth: true }
                            Label {
                                // GraphicsInfo requires import QtQuick 6.5!
                                text: GraphicsInfo.api === GraphicsInfo.Software ? "Software/CPU" :
                                      (GraphicsInfo.api === GraphicsInfo.OpenGL ? "OpenGL" :
                                      (GraphicsInfo.api === GraphicsInfo.Direct3D11 ? "Direct3D 11" :
                                      (GraphicsInfo.api === GraphicsInfo.Direct3D12 ? "Direct3D 12" :
                                      (GraphicsInfo.api === GraphicsInfo.Vulkan ? "Vulkan" : "Unknown"))))
                                color: "white"; font.bold: true; font.pixelSize: 11; font.family: "Monospace"
                            }
                        }
                        RowLayout {
                            Label { text: "Active Device:"; color: "#aaa"; font.pixelSize: 11; Layout.fillWidth: true }
                            Label {
                                text: GraphicsInfo.renderableType === GraphicsInfo.SurfaceTexture ? "Unknown" :
                                      (GraphicsInfo.renderableType === GraphicsInfo.Window ? "Window Render" : GraphicsInfo.renderableType)

                                // Unfortunately, Qt 6 doesn't easily expose the physical string name of the GPU directly to QML.
                                // But we can check if it's hardware accelerated!
                                onTextChanged: loadMonitorPopup.capturedDeviceType = text
                                color: "white"; font.bold: true; font.pixelSize: 11; font.family: "Monospace"
                            }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: "#222" }

                    // 2. CPU & RAM
                    ColumnLayout {
                        Layout.fillWidth: true; spacing: 2
                        Label { text: "CPU: " + loadMonitorPopup.cpuName; color: "#aaa"; font.pixelSize: 10; font.bold: true }
                        RowLayout {
                            Label { text: "Load:"; color: "white"; font.pixelSize: 12; Layout.fillWidth: true }
                            Label { text: loadMonitorPopup.cpuLoad; color: "#ffcc00"; font.bold: true; font.family: "Monospace" }
                        }
                        RowLayout {
                            Label { text: "RAM:"; color: "white"; font.pixelSize: 12; Layout.fillWidth: true }
                            Label { text: loadMonitorPopup.ramLoad; color: "white"; font.bold: true; font.family: "Monospace" }
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: "#222" }

                    // 3. MULTI-GPU GENERATOR
                    Label { text: "GRAPHICS ACCELERATORS"; color: "#aaa"; font.pixelSize: 10; font.bold: true }

                    Repeater {
                    model: gpuModel
                    delegate: Rectangle {
                        id: gpuDelegate
                        Layout.fillWidth: true

                        // FIX 1: Make the box taller so text fits
                        height: 120

                        color: "#1a1a1a"; radius: 6; border.color: "#333"

                        property bool isSelected: {
                            // If the user hasn't clicked anything yet, use the Label capture
                            if (loadMonitorPopup.sessionChoice === -1) {
                                if (loadMonitorPopup.capturedDeviceType === "Window Render") {
                                    return model.index === 0;
                                }
                                return loadMonitorPopup.capturedDeviceType === String(model.index);
                            }
                            // If the user CLICKED a button, this button is selected ONLY if it matches that click
                            return model.index === loadMonitorPopup.sessionChoice;
                        }

                        ColumnLayout {
                            anchors.fill: parent; anchors.margins: 10; spacing: 2
                            RowLayout {
                                Label {
                                    text: "GPU " + model.index + ": " + model.name;
                                    color: "white"; font.bold: true; font.pixelSize: 11;
                                    Layout.fillWidth: true; elide: Text.ElideRight
                                }

                                Button {
                                    text: gpuDelegate.isSelected ? "Selected ✓" : "Set as Default"
                                    scale: 0.8;
                                    palette.buttonText: gpuDelegate.isSelected ? "#33ffbb" : "white"

                                    // Locked if it's the current selection
                                    enabled: !gpuDelegate.isSelected

                                    onClicked: {
                                        // 1. Instantly flip the UI selection to THIS index
                                        loadMonitorPopup.sessionChoice = model.index;

                                        // 2. Tell Python to save it
                                        backend.setDefaultGpu(model.index);

                                        // 3. Show the "Restart to apply" message
                                        restartToast.show();
                                    }
                                }
                            }
                            RowLayout {
                                Label { text: "Load:"; color: "#aaa"; font.pixelSize: 11; Layout.fillWidth: true }
                                Label { text: model.load; color: "#ffcc00"; font.bold: true; font.pixelSize: 12; font.family: "Monospace" }
                            }

                            // FIX 2: Split Temperature into its own row
                            RowLayout {
                                Label { text: "Temperature:"; color: "#aaa"; font.pixelSize: 11; Layout.fillWidth: true }
                                Label { text: model.temp; color: "white"; font.bold: true; font.pixelSize: 12; font.family: "Monospace" }
                            }

                            // FIX 3: Split VRAM into its own row
                            RowLayout {
                                Label { text: "VRAM:"; color: "#aaa"; font.pixelSize: 11; Layout.fillWidth: true }
                                Label { text: model.vram; color: "white"; font.bold: true; font.pixelSize: 12; font.family: "Monospace" }
                            }
                        }
                    }
                }
                }
            }
            Button { text: "Close"; Layout.alignment: Qt.AlignRight; onClicked: loadMonitorPopup.close() }
        }
    }


    function loadShaderLibrary() {
        let xhr = new XMLHttpRequest();
        xhr.open("GET", Qt.resolvedUrl("TRANSFORMATIONS/shaders.json"));
        xhr.onreadystatechange = function() {
            if (xhr.readyState === XMLHttpRequest.DONE && xhr.status === 200) {
                let response = JSON.parse(xhr.responseText);
                // Ensure we assign the array, not the object wrapper
                shaderManifest = (response.shaders && Array.isArray(response.shaders))
                                 ? response.shaders
                                 : (Array.isArray(response) ? response : []);

                // Only scan AFTER the manifest is guaranteed to be set
                console.log("DEBUG: Load successful. Manifest length: " + shaderManifest.length);
                console.log(shaderManifest)
                scanShaderFolder();
            }
        }
        xhr.send();
    }

    function scanShaderFolder() {
        console.log("DEBUG: --- Starting Scan ---");
        console.log("DEBUG: Current Manifest Data: " + JSON.stringify(shaderManifest));

        // 1. Declare the missing 'results' variable
        let results = [];

        // 2. Safely handle the manifest
        let manifestArray = Array.isArray(shaderManifest) ? shaderManifest : [];

        for(let i = 0; i < shaderFolderModel.count; i++) {
            let fName = shaderFolderModel.get(i, "fileName");

            // Use a robust check: filename match
            let manifestEntry = manifestArray.find(s => s.file && s.file.includes(fName));

            console.log("DEBUG: Checking '" + fName + "'. Match found: " + !!manifestEntry);

            results.push({
                file: fName,
                isRegistered: !!manifestEntry,
                data: manifestEntry || { "name": fName, "file": fName }
            });
        }

        // 3. Update the property
        availableShaders = results;
    }
    // A: The Warning Popup for Unregistered Shaders
    MessageDialog {
        id: unregisteredWarning
        property string selectedFile: "" // Add this!
        property int targetIndex: -1    // Add this too!

        title: "Warning: Unregistered Shader"
        text: "This .qsb file is not listed in shaders.json. Apply anyway?"
        buttons: MessageDialog.Yes | MessageDialog.No

        onAccepted: {
            // You need to actually define this function elsewhere or call workspaceModel.setProperty here
            workspaceModel.setProperty(targetIndex, "shaderFile", selectedFile);
        }
    }

    // B: The Parameter Input Popup
    Popup {
        id: parameterPopup
        modal: true
        property int targetIndex: -1 // Explicitly store the index here too
        property string stagedFile: "" // New holding property

        // Center the popup
        x: (root.width - width) / 2
        y: (root.height - height) / 2

        ColumnLayout {
            anchors.margins: 15
            spacing: 10

            Label {
                text: activeShaderManifest.name || "Unknown Shader";
                font.bold: true; color: "#00ffff"
            }
            Label {
                text: activeShaderManifest.comments || "";
                font.pixelSize: 11; color: "#aaa"; Layout.preferredWidth: 250; wrapMode: Text.WordWrap
            }

            Repeater {
                model: activeShaderManifest.parameters
                delegate: RowLayout {
                    spacing: 10

                    // 1. Label with Type Hint
                    Column {
                        Label { text: modelData.name; color: "white"; font.bold: true }
                        Label {
                            text: "(" + modelData.type + ")";
                            color: "#555"; font.pixelSize: 10
                        }
                    }

                    TextField {
                        id: paramInput
                        placeholderText: modelData.default.toString()
                        text: activeShaderParams[modelData.name] !== undefined ? activeShaderParams[modelData.name].toString() : ""
                        palette.text: acceptableInput ? "white" : "#ff6666"
                        palette.base: "#333"

                        // Use a loader to dynamically swap the validator based on the type
                        validator: validatorLoader.item

                        Loader {
                            id: validatorLoader
                            active: true
                            sourceComponent: {
                                if (modelData.type === "int") return intValidatorComp
                                return doubleValidatorComp
                            }
                        }

                        Component { id: intValidatorComp; IntValidator { bottom: -9999; top: 9999 } }
                        Component { id: doubleValidatorComp; DoubleValidator { bottom: -9999; top: 9999 } }

                        onTextEdited: {
                            if (acceptableInput) {
                                let temp = activeShaderParams
                                temp[modelData.name] = (modelData.type === "int") ? parseInt(text) : parseFloat(text)
                                activeShaderParams = temp
                            }
                        }
                    }
                }
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                Button {
                    text: "Cancel"
                    onClicked: parameterPopup.close()
                }
                Button {
                    text: "Apply"
                    highlighted: true
                    onClicked: {
                        let cleanParams = {};
                        let manifestParams = activeShaderManifest.parameters || [];

                        // STRICT VALIDATION LOOP
                        for (let i = 0; i < manifestParams.length; i++) {
                            let p = manifestParams[i];
                            let rawVal = activeShaderParams[p.name];

                            if (p.type === "real") {
                                let num = parseFloat(rawVal);
                                if (isNaN(num)) {
                                    // FAIL: User typed something that isn't a number
                                    console.error("TYPE ERROR: " + p.name + " must be a real number!");
                                    return; // Stop the apply process
                                }
                                cleanParams[p.name] = num;
                            } else if (p.type === "int") {
                                cleanParams[p.name] = parseInt(rawVal);
                            } else {
                                cleanParams[p.name] = rawVal;
                            }
                        }

                        workspaceModel.setProperty(parameterPopup.targetIndex, "shaderParams", cleanParams);
                        workspaceModel.setProperty(parameterPopup.targetIndex, "shaderFile", parameterPopup.stagedFile);
                        parameterPopup.close();
                    }
                }
            }
        }
    }

    // --- NEW: Dynamic Workspace Model ---
    ListModel {
        id: workspaceModel
        // Add this to ensure all roles are strictly defined at start
        dynamicRoles: true

        Component.onCompleted: {
            // Use a consistent structure for every single append operation
            append({
                "name": "Main Area",
                "pluginSource": "",
                "stackedPlugins": [], // <--- ADD THIS ARRAY
                "active": true,
                "pluginName": "",
                "areaId": 1,
                "visualMode": 0,
                "shaderFile": "",
                "shaderParams": {}, // Ensure this is always an empty Map/Object
                "settingsLocked": false // <--- ADDED
            });
        }
    }

    // --- Step 1: Interface Scanner ---
    FolderListModel {
        id: interfaceFolderModel
        folder: "file:./plugin_interfaces"
        nameFilters: ["*.qml"]
        showDirs: false
    }

    FolderListModel {
        id: shaderFolderModel
        folder: Qt.resolvedUrl("TRANSFORMATIONS/")
        nameFilters: ["*.qsb"]
        showDirs: false
        // Force a scan whenever the count changes or the folder is ready
        onCountChanged: {
            if (count > 0) {
                console.log("DEBUG: Folder loaded, found " + count + " files.");
                scanShaderFolder();
            }
        }
    }

    // --- Step 1: Interface Scanner (Updated) ---
    Instantiator {
        id: interfaceInstantiator
        model: interfaceFolderModel
        delegate: Loader {
            active: true
            source: model.fileUrl
            onLoaded: {
                let obj = item;
                let isSkin = (obj.interfaceType === "PianoSkin");
                let catLabel = "";

                if (isSkin) {
                    // Skins stay dynamic (only show if implemented)
                    let rawCat = (obj.category || "").replace(";", "").trim();
                    catLabel = "PianoSkin" + (rawCat === "" ? "" : " " + rawCat);
                } else {
                    // GRAPHICS: Register category immediately even if empty
                    catLabel = (obj.interfaceType || "Unknown") + (obj.isTraining ? " Training" : " Free Play");

                    let cats = root.categories;
                    if (cats.indexOf(catLabel) === -1) {
                        cats.push(catLabel);
                        root.categories = []; // Trigger Refresh
                        root.categories = cats;
                    }
                }

                let functions = [];
                for (let prop in obj) {
                    if (typeof obj[prop] === "function") functions.push(prop);
                }

                let currentRules = root.interfaceRules;
                currentRules[catLabel] = functions;
                root.interfaceRules = currentRules;

                if (index === interfaceFolderModel.count - 1) root.interfacesLoaded = true;
                active = false;
            }
        }
    }

    // --- Step 2: Plugin Scanner ---
    FolderListModel {
        id: pluginFolderModel
        folder: "file:./plugins"
        nameFilters: ["*.qml"]
        showDirs: false
    }

    // --- Step 2: Plugin Scanner (Validation Only) ---
    Instantiator {
        id: pluginScanner
        model: pluginFolderModel
        active: root.interfacesLoaded && pluginFolderModel.status === FolderListModel.Ready
        delegate: Loader {
            active: true
            source: model.fileUrl
            onLoaded: {
                let obj = item;
                if (obj.interfaceType === "PianoSkin") { active = false; return; }

                let cat = (obj.interfaceType || "Unknown") + (obj.isTraining ? " Training" : " Free Play");

                if (root.interfaceRules[cat]) {
                    let required = root.interfaceRules[cat];
                    if (required.every(fnName => typeof obj[fnName] === "function")) {
                        let groups = root.validPlugins;
                        if (!groups[cat]) groups[cat] = [];

                        if (!groups[cat].some(p => p.fileSource === model.fileUrl.toString())) {
                            groups[cat].push({ "displayName": obj.pluginName, "fileSource": model.fileUrl });
                            root.validPlugins = groups;
                            root.validPluginsChanged();
                            // We don't touch root.categories here anymore!
                        }
                    }
                }
                active = false;
            }
        }
    }



    FolderListModel {
        id: skinFolderModel
        folder: "file:./skins"
        nameFilters: ["*.qml"]
        showDirs: false
    }



    // --- Step 3: Skin Scanner ---
    Instantiator {
        id: skinScanner
        model: skinFolderModel
        active: root.interfacesLoaded
        delegate: Loader {
            active: true
            source: model.fileUrl
            onLoaded: {
                let obj = item;
                if (obj && obj.interfaceType === "PianoSkin") {
                    let rawCat = (obj.category || "").replace(";", "").trim();
                    let catLabel = "PianoSkin" + (rawCat === "" ? "" : " " + rawCat);

                    let ruleLookup = root.interfaceRules[catLabel] ? catLabel : "PianoSkin";
                    let required = root.interfaceRules[ruleLookup];

                    if (required && required.every(fnName => typeof obj[fnName] === "function")) {
                        let groups = root.validSkins;
                        if (!groups[catLabel]) groups[catLabel] = [];

                        let urlStr = model.fileUrl.toString();
                        if (!groups[catLabel].some(s => s.fileSource === urlStr)) {
                            groups[catLabel].push({ "displayName": obj.pluginName || model.fileName, "fileSource": urlStr });

                            // --- ONLY ADD PIANO CATEGORY IF A SKIN EXISTS ---
                            let pCats = root.pianoCategories;
                            if (pCats.indexOf(catLabel) === -1) {
                                pCats.push(catLabel);
                                root.pianoCategories = []; root.pianoCategories = pCats;
                            }

                            root.validSkins = {}; root.validSkins = groups;
                            root.validSkinsChanged();
                        }
                    }
                }
                active = false;
            }
        }
    }

    // --- Plugin & Interface Logic ---
    function broadcastNote(note, isPressed) {
        // console.log('Action:', note, ': ', isPressed)
        let plugins = root.activePlugins;
        for (let i = 0; i < plugins.length; i++) {
            // Fix: Added check for 'plugins[i]' to ensure it's not null/undefined
            if (plugins[i] && typeof plugins[i].onNoteEvent === "function") {
                plugins[i].onNoteEvent(note, isPressed);
            }
        }
    }

    function initializePlugin(loader, errorTextItem, modelIndex) {
        let item = loader.item;
        if (!item) return;
        let isValid = item.hasOwnProperty("pluginName") && item.hasOwnProperty("onNoteEvent") && item.hasOwnProperty("keys");
        if (isValid) {
            errorTextItem.visible = false;
            item.keys = root.keyRects;
            // Feb 3rd Fix: Calibrate height
            if (item.hasOwnProperty("maxHeight")) item.maxHeight = 0.7;
            workspaceModel.setProperty(modelIndex, "pluginName", item.pluginName);
        } else {
            errorTextItem.text = "INCOMPATIBLE PLUGIN";
            errorTextItem.visible = true;
        }
    }

    // --- Graphics Settings Popup ---

    Popup {
        id: graphicsPopup
        x: parent.width - width - 20; y: 60; width: 420
        height: Math.min(750, root.height - 100)
        modal: true; focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { color: "#1a1a1a"; border.color: "#00ffff"; radius: 8 }

        property var pendingEdits: ({})
        property bool hasChanges: Object.keys(pendingEdits).length > 0
        property string statusMsg: "Ready"

        ColumnLayout {
            anchors.fill: parent; anchors.margins: 15; spacing: 12

            Label { text: "MANUAL GEOMETRY CONTROL"; color: "#00ffff"; font.bold: true; Layout.alignment: Qt.AlignHCenter }

            // --- THE TRUTH (PIANO ANCHOR) ---
            Rectangle {
                Layout.fillWidth: true
                // Increased height to fit both rows
                height: 80
                color: "#252525"
                radius: 4
                border.color: "#ffcc00"

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 5
                    spacing: 2 // Tighten the vertical gap between text and buttons

                    // Row 1: The Bounds Text
                    Label {
                        Layout.alignment: Qt.AlignHCenter
                        text: "PIANO BOUNDS: " + Math.round(pianoSection.y) + " ➔ " + Math.round(pianoSection.y + pianoSection.height)
                        color: "#ffcc00"
                        font.bold: true
                        font.family: "Monospace"
                    }

                    // Row 2: The Buttons
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 12

                        Label {
                            text: "PIANO DESIGN"
                            color: "#aaa"
                            font.pixelSize: 9
                            font.bold: true
                        }

                        Button {
                            text: root.activeSkinItem ? root.activeSkinItem.pluginName : "Select Design"
                            scale: 0.8
                            onClicked: { areaMenu.targetIndex = -1; areaMenu.popup(); }
                        }
                        Button {
                            visible: root.activeSkinItem !== null
                            scale: 0.8; width: 40

                            // --- SMART UI SYNC ---
                            text: {
                                if (!root.activeSkinItem) return "🔒";
                                if (root.activeSkinItem.hasOwnProperty("showSettings")) {
                                    return root.activeSkinItem.showSettings ? "🔒" : "🔓";
                                } else if (root.activeSkinItem.hasOwnProperty("suppressNonVital")) {
                                    return root.activeSkinItem.suppressNonVital ? "🔓" : "🔒";
                                }
                                return "🔒";
                            }

                            hoverEnabled: true
                            ToolTip.visible: hovered;
                            ToolTip.text: text === "🔓" ? "Unlock Settings" : "Lock Settings"

                            onClicked: {
                                if (root.activeSkinItem) {
                                    if (root.activeSkinItem.hasOwnProperty("showSettings")) {
                                        root.activeSkinItem.showSettings = !root.activeSkinItem.showSettings;
                                    } else if (root.activeSkinItem.hasOwnProperty("suppressNonVital")) {
                                        root.activeSkinItem.suppressNonVital = !root.activeSkinItem.suppressNonVital;
                                    }
                                }
                            }
                        }
                        Button {
                            text: "⚙"
                            scale: 0.8
                            width: 40
                            onClicked: if(root.activeSkinItem) root.activeSkinItem.showSettings()
                        }
                    }
                }
            }

            ListView {
                id: configList
                Layout.fillWidth: true; Layout.fillHeight: true; model: workspaceModel; spacing: 8; clip: true
                delegate: Rectangle {
                    width: configList.width - 10; height: 130; color: "#2a2a2a"; radius: 4
                    property Item vItem: mainSplit.itemAt(index)

                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 10; spacing: 4
                        // RowLayout {
                        //     Text { text: model.name; color: "#00ffff"; font.bold: true;Layout.minimumWidth: 40}
                        //     Item { Layout.fillWidth: true }
                        //     Button {
                        //         // Fix: Bind text to model.pluginName. If empty, show "Select Plugin"
                        //         text: model.pluginName !== "" ? model.pluginName : "Select Plugin"
                        //         scale: 0.8;
                        //         onClicked: { areaMenu.targetIndex = index; areaMenu.popup(); }
                        //     }
                        //     Button {
                        //         visible: model.pluginName !== ""
                        //         text: model.settingsLocked ? "🔓" : "🔒"
                        //         scale: 0.8
                        //         hoverEnabled: true
                        //         ToolTip.text: model.settingsLocked ? "Unlock Settings" : "Lock Settings"
                        //         onClicked: workspaceModel.setProperty(index, "settingsLocked", !model.settingsLocked)
                        //     }
                        //     Button {
                        //         text: "✕"; scale: 0.8; palette.buttonText: "red";
                        //         onClicked: {
                        //             workspaceModel.remove(index);
                        //             // Space is immediately redistributed to remaining areas
                        //             root.rebalanceWorkspace();
                        //         }
                        //     }
                        //     // 2. Stack Another Button (Visible if 1 plugin exists)
                        //     Button {
                        //         visible: model.pluginName !== "" && model.stackedPlugins.count === 0
                        //         text: "Stack"
                        //         palette.buttonText: "#ffcc00"
                        //         scale: 0.8
                        //         onClicked: { areaMenu.targetIndex = index; areaMenu.isStacking = true; areaMenu.popup(); }
                        //     }
                        //
                        //     // 3. Manage Stack Button (Visible if >= 2 plugins exist)
                        //     Button {
                        //         visible: model.pluginName !== "" && model.stackedPlugins.count > 0
                        //         text: "Manage Stack (" + (model.stackedPlugins.count + 1) + ")"
                        //         palette.buttonText: "#00ffff"
                        //         scale: 0.8
                        //         onClicked: { manageStackPopup.openFor(index); }
                        //     }
                        //     Button {
                        //         text: model.shaderFile !== "" ? model.shaderFile : "Select Shader"
                        //         scale: 0.8
                        //         onClicked: {
                        //             root.currentShaderTargetIndex = index; // Set the root tracker
                        //             shaderSelectionMenu.open();
                        //         }
                        //     }
                        //
                        // }
                        RowLayout {
                // 1. Tighter spacing between the logical footprints
                spacing: 2

                Text { text: model.name; color: "#00ffff"; font.bold: true; Layout.preferredWidth: 45 }

                Item { Layout.fillWidth: true } // Spacer

                Button {
                    text: model.pluginName !== "" ? model.pluginName : "Select Plugin"
                    scale: 0.8
                    // 2. We set preferredWidth manually to reclaim the "ghost gaps"
                    // created by scale: 0.8. A standard button is ~100-120.
                    Layout.preferredWidth: 85
                    onClicked: { areaMenu.targetIndex = index; areaMenu.popup(); }
                }
                Button {
                    visible: model.pluginName !== ""
                    text: model.settingsLocked ? "🔓" : "🔒"
                    scale: 0.8
                    Layout.preferredWidth: 32 // Snug footprint for small icons
                    hoverEnabled: true
                    ToolTip.text: model.settingsLocked ? "Unlock Settings" : "Lock Settings"
                    onClicked: workspaceModel.setProperty(index, "settingsLocked", !model.settingsLocked)
                }
                Button {
                    text: "✕"; scale: 0.8; palette.buttonText: "red";
                    Layout.preferredWidth: 32 // Snug footprint
                    onClicked: {
                        workspaceModel.remove(index);
                        root.rebalanceWorkspace();
                    }
                }
                Button {
                    visible: model.pluginName !== "" && model.stackedPlugins.count === 0
                    text: "Stack"
                    palette.buttonText: "#ffcc00"
                    scale: 0.8
                    Layout.preferredWidth: 55
                    onClicked: { areaMenu.targetIndex = index; areaMenu.isStacking = true; areaMenu.popup(); }
                }
                Button {
                    visible: model.pluginName !== "" && model.stackedPlugins.count > 0
                    // 3. Shortened label text to save even more space
                    text: "Stack (" + (model.stackedPlugins.count + 1) + ")"
                    palette.buttonText: "#00ffff"
                    scale: 0.8
                    Layout.preferredWidth: 75
                    onClicked: { manageStackPopup.openFor(index); }
                }
                Button {
                    // 4. Truncate shader name to hide ".qsb" extension
                    text: model.shaderFile !== "" ? model.shaderFile.replace(".qsb", "") : "Shader"
                    scale: 0.8
                    Layout.preferredWidth: 80
                    onClicked: {
                        root.currentShaderTargetIndex = index;
                        shaderSelectionMenu.open();
                    }
                }
            }

                        RowLayout {
                            spacing: 15
                            Column {
                                Label { text: "Y RANGE"; color: "#aaa"; font.pixelSize: 9 }
                                Row {
                                    spacing: 5
                                    TextField {
                                        id: yFromInput
                                        // Use a simpler assignment to prevent feedback loops
                                        placeholderText: vItem ? Math.round(vItem.y).toString() : "0"
                                        text: graphicsPopup.pendingEdits[index + "_yF"] || ""
                                        width: 75; font.pixelSize: 11; palette.text: "white"; palette.base: "#111"
                                        onTextEdited: { // Only triggers on USER input
                                            let edits = graphicsPopup.pendingEdits;
                                            edits[index + "_yF"] = text;
                                            graphicsPopup.pendingEdits = edits;
                                            graphicsPopup.hasChanges = true;
                                        }
                                    }
                                    Label { text: "➔"; color: "white" }
                                    TextField {
                                        id: yToInput
                                        placeholderText: vItem ? Math.round(vItem.y + vItem.height).toString() : "0"
                                        text: graphicsPopup.pendingEdits[index + "_yT"] || ""
                                        width: 75; font.pixelSize: 11; palette.text: "white"; palette.base: "#111"
                                        onTextEdited: {
                                            let edits = graphicsPopup.pendingEdits;
                                            edits[index + "_yT"] = text;
                                            graphicsPopup.pendingEdits = edits;
                                            graphicsPopup.hasChanges = true;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // --- STATUS FEEDBACK ---
            Text {
                text: graphicsPopup.statusMsg; color: text.includes("Overlap") ? "red" : "#888"
                font.pixelSize: 10; Layout.alignment: Qt.AlignHCenter; visible: graphicsPopup.hasChanges
            }

            // --- BATCH BUTTONS ---
            RowLayout {
                visible: graphicsPopup.hasChanges; spacing: 10; Layout.fillWidth: true
                Button {
                    text: "Try Applying Changes"; Layout.fillWidth: true; palette.button: "#006600"; palette.buttonText: "white"
                    onClicked: {
                        let proposedHeights = [];
                        let totalProposedHeight = 0;
                        let overlap = false;

                        // 1. Calculate the heights based on the user's "From/To" inputs
                        for (let i = 0; i < workspaceModel.count; i++) {
                            let itm = mainSplit.itemAt(i);
                            if (!itm) continue;

                            let valF = graphicsPopup.pendingEdits[i + "_yF"];
                            let valT = graphicsPopup.pendingEdits[i + "_yT"];

                            // Fallback to current reality if input is empty
                            let yF = (valF !== undefined && valF !== "") ? parseFloat(valF) : itm.y;
                            let yT = (valT !== undefined && valT !== "") ? parseFloat(valT) : (itm.y + itm.height);

                            let h = yT - yF;

                            if (h <= 10) {
                                graphicsPopup.statusMsg = "Area " + (i+1) + " is too small!";
                                return;
                            }

                            proposedHeights.push({ id: i, h: h, yF: yF, yT: yT });
                        }

                        // 2. STABILITY CHECK: Logic to ensure we don't overlap with the PIANO
                        // The last area's Y-To should not exceed pianoSection.y
                        let lastArea = proposedHeights[proposedHeights.length - 1];
                        if (lastArea && lastArea.yT > pianoSection.y + 5) { // 5px margin of error
                            overlap = true;
                            graphicsPopup.statusMsg = "Overlap with Piano!";
                        }

                        // 3. INTERNAL OVERLAP CHECK
                        for (let i = 0; i < proposedHeights.length; i++) {
                            for (let j = i + 1; j < proposedHeights.length; j++) {
                                if (proposedHeights[i].yF < proposedHeights[j].yT && proposedHeights[i].yT > proposedHeights[j].yF) {
                                    overlap = true;
                                    graphicsPopup.statusMsg = "Areas " + (i+1) + " & " + (j+1) + " Overlap!";
                                    break;
                                }
                            }
                        }

                        if (!overlap) {
                            graphicsPopup.statusMsg = "Applying...";
                            for (let i = 0; i < proposedHeights.length; i++) {
                                let target = mainSplit.itemAt(proposedHeights[i].id);
                                // We set preferredHeight. SplitView will stack them in order.
                                target.SplitView.preferredHeight = proposedHeights[i].h;
                            }
                            graphicsPopup.pendingEdits = {};
                            graphicsPopup.hasChanges = false;
                            graphicsPopup.statusMsg = "Success";
                        }
                    }
                }
                Button {
                    text: "Cancel"; Layout.fillWidth: true
                    onClicked: { graphicsPopup.pendingEdits = {}; graphicsPopup.hasChanges = false; graphicsPopup.statusMsg = "Ready"; }
                }
            }

            Button {
                text: "+ Add Area"; Layout.fillWidth: true; palette.buttonText: "#00ffff"
                onClicked: {
                    workspaceModel.insert(0, {
                        "name": "Area " + root.nextAreaId++,
                        "pluginSource": "", "active": true, "pluginName": "", "stackedPlugins": [], "areaId": root.nextAreaId, "visualMode": 0, "shaderFile": "", "shaderParams": {}, "settingsLocked": false
                    });
                    // Immediate re-calculation
                    root.rebalanceWorkspace();
                }
            }
        }
    }

    // Global Menu for Plugin Selection
    // Global Menu for Plugin Selection
    // Global Menu for Plugin Selection
    Menu {
        id: areaMenu
        property int targetIndex: -1
        property bool isStacking: false // <--- ADD THIS PROPERTY

        Instantiator {
            // Force the model to refresh when categories or skins change
            model: {
                let dummy = root.validSkins; // Reference this to create a binding
                return areaMenu.targetIndex === -1 ? root.pianoCategories : root.categories
            }

            delegate: Menu {
                id: subMenu
                title: modelData // e.g. "PianoSkin special"

                Instantiator {
                    // Accessing the specific array for this category
                    model: areaMenu.targetIndex === -1 ?
                           (root.validSkins[modelData] || []) :
                           (root.validPlugins[modelData] || [])

                    delegate: MenuItem {
                        text: modelData.displayName
                        onTriggered: {
                            if (areaMenu.targetIndex === -1) {
                                root.pianoSkinSource = modelData.fileSource;
                            // } else {
                            //     workspaceModel.setProperty(areaMenu.targetIndex, "pluginSource", modelData.fileSource);
                            // }
                            } else {
                                // ---> NEW LOGIC: Stack vs Replace
                                if (areaMenu.isStacking) {
                                    let stack = workspaceModel.get(areaMenu.targetIndex).stackedPlugins;
                                    stack.append({"name": modelData.displayName, "source": modelData.fileSource, "settingsLocked": false});
                                    if (manageStackPopup.opened) manageStackPopup.refreshList(); // Live sync
                                } else {
                                    workspaceModel.setProperty(areaMenu.targetIndex, "pluginSource", modelData.fileSource);
                                    workspaceModel.setProperty(areaMenu.targetIndex, "pluginName", modelData.displayName);
                                    workspaceModel.setProperty(areaMenu.targetIndex, "settingsLocked", false); // Reset lock on new base
                                    workspaceModel.get(areaMenu.targetIndex).stackedPlugins.clear(); // Clear stack on new base
                                }
                            }

                        }
                    }
                    onObjectAdded: (idx, obj) => subMenu.addItem(obj)
                    onObjectRemoved: (idx, obj) => subMenu.removeItem(obj)
                }
            }
            onObjectAdded: (idx, obj) => areaMenu.insertMenu(idx, obj)
            onObjectRemoved: (idx, obj) => areaMenu.removeMenu(obj)
        }
    }

    header: ToolBar {
        background: Rectangle { color: "#222" }
        RowLayout {
            anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
            Label { text: "LEPP PIANO"; color: "#00ffff"; font.bold: true; font.pixelSize: 16 }
            Item { Layout.fillWidth: true }
            Button { text: "⚙ Graphics"; onClicked: graphicsPopup.open() }
            Button { text: "Settings"; onClicked: if(backend) backend.showSettings() }
            Button { text: "📊 Observe Load"; onClicked: loadMonitorPopup.open() }

            // ── Recording indicator dot (pulsing red when active) ──
            Rectangle {
                id: recDot
                width: 10; height: 10; radius: 5
                color: "#ff2222"
                visible: root.isRecording
                SequentialAnimation on opacity {
                    loops: Animation.Infinite
                    running: root.isRecording
                    NumberAnimation { from: 1.0; to: 0.2; duration: 600; easing.type: Easing.InOutSine }
                    NumberAnimation { from: 0.2; to: 1.0; duration: 600; easing.type: Easing.InOutSine }
                }
            }

            // ── Record / Stop button ──
            Button {
                id: recordBtn
                text: root.isRecording ? "⏹ Stop" : "⏺ Record"
                palette.buttonText: root.isRecording ? "#ff4444" : "#00ffcc"
                font.bold: true
                onClicked: root.isRecording ? root.stopRecording() : recordingOptionsDialog.open()
                ToolTip.visible: hovered
                ToolTip.text: root.isRecording
                    ? "Stop recording (saves to recordings/ folder)"
                    : "Start screen recording – no audio yet"
            }
            Button {
                text: gameMode === "freeplay" ? "🎮 PC Mode" : "🎹 Free Play"
                onClicked: {
                    if (gameMode === "freeplay") {
                        gameMode = "pcmode"
                    } else {
                        gameMode = "freeplay"
                        backend.stopPlayback()
                    }
                }
            }
            Button {
                visible: gameMode === "pcmode"
                text: "📂 Load MIDI"
                onClicked: backend.loadMidi()
            }
            // Play / Pause toggle — reflects backend.playing
            Button {
                visible: gameMode === "pcmode" && midiLoaded
                text: backend.playing ? "⏸ Pause" : "▶ Play"
                palette.buttonText: backend.playing ? "#ffcc00" : "#00ffcc"
                font.bold: true
                onClicked: backend.togglePlayback()
                ToolTip.visible: hovered
                ToolTip.text: backend.playing
                    ? "Pause playback (keeps position)"
                    : "Play (resumes from pause position, or starts from 0)"
            }
            // Stop — reset to beginning, silence everything
            Button {
                visible: gameMode === "pcmode" && midiLoaded
                text: "⏹"
                onClicked: backend.stopPlayback()
                ToolTip.visible: hovered
                ToolTip.text: "Stop (reset to start)"
            }
            // Mute — silence audio but keep visuals
            Button {
                visible: gameMode === "pcmode" && midiLoaded
                text: backend.muted ? "🔇 Muted" : "🔊 Audio"
                palette.buttonText: backend.muted ? "#ff5555" : "#cccccc"
                onClicked: backend.toggleMute()
                ToolTip.visible: hovered
                ToolTip.text: backend.muted
                    ? "Audio is muted — only visual notes firing. Click to unmute."
                    : "Mute audio (visuals continue)"
            }
        }
    }


    SplitView {
        id: mainSplit
        anchors.fill: parent
        orientation: Qt.Vertical

        handle: Rectangle {
            implicitHeight: 4
            // If locked, make it invisible and non-interactive (width/height 0 effectively)
            color: root.lockResizer ? "transparent" : (SplitHandle.pressed ? "#00ffff" : "#333")

            // The "grip" line also hides when locked
            Rectangle {
                anchors.centerIn: parent; width: 40; height: 2;
                color: "#666"
                visible: !root.lockResizer
            }
        }

        // --- 1. DYNAMIC PLUGINS ---
        Instantiator {
            model: workspaceModel
            onObjectAdded: (index, object) => mainSplit.insertItem(index, object)
            onObjectRemoved: (index, object) => mainSplit.removeItem(object)

            delegate: Rectangle {
                SplitView.fillWidth: true
                SplitView.fillHeight: true
                color: "transparent"
                Text {
                    anchors.top: parent.top
                    text: "Shader: " + model.shaderFile + " | Params: " + JSON.stringify(model.shaderParams)
                    color: "white"
                    z: 100
                }
                property Item activeShaderEffect: null

                Item {
                    id: pluginWrapper
                    anchors.fill: parent

                    property var shaderComponent: null
                    property string _lastTempPath: ""   // ← add this
                    layer.enabled: model.shaderFile !== ""
                    layer.effect: shaderComponent
                    layer.format: ShaderEffectSource.RGBA

                    // 2. PLUGIN LOADER
                    Loader {
                        id: screenLoader; anchors.fill: parent
                        active: model.active
                        source: model.pluginSource
                        onLoaded: {
                            if (!item) return;

                            // --- SYNC STARTING POINT ---
                            if (item.hasOwnProperty("showSettings")) {
                                workspaceModel.setProperty(index, "settingsLocked", !item.showSettings);
                            } else if (item.hasOwnProperty("suppressNonVital")) {
                                workspaceModel.setProperty(index, "settingsLocked", item.suppressNonVital);
                            }

                            if (item.hasOwnProperty("maxHeight")) item.maxHeight = 0.7;
                            root.initializePlugin(this, errTxt, index);

                            let plugins = root.activePlugins;
                            if (typeof item.onNoteEvent === "function") {
                                plugins.push(item);
                                root.activePlugins = plugins;
                            }
                        }
                        Binding {
                            target: screenLoader.item
                            property: "suppressNonVital"
                            value: model.settingsLocked
                            restoreMode: Binding.RestoreNone
                            when: screenLoader.status === Loader.Ready && screenLoader.item && "suppressNonVital" in screenLoader.item
                        }
                        Binding {
                            target: screenLoader.item
                            property: "showSettings"
                            value: !model.settingsLocked
                            restoreMode: Binding.RestoreNone
                            when: screenLoader.status === Loader.Ready && screenLoader.item && "showSettings" in screenLoader.item
                        }
                        Component.onDestruction: {
                            let plugins = root.activePlugins;
                            let idx = plugins.indexOf(item);
                            if (idx > -1) {
                                plugins.splice(idx, 1);
                                root.activePlugins = plugins;
                            }
                        }
                    }


                    // ---> PASTE THIS RIGHT BELOW screenLoader <---
                    Repeater {
                        model: stackedPlugins // Binds to the array we added to the model!
                        Loader {
                            anchors.fill: parent
                            active: true
                            source: model.source
                            z: index + 1 // Forces rendering ON TOP of the base loader!

                            onLoaded: {
                                if (!item) return;

                                // --- SYNC STARTING POINT FOR STACKED PLUGINS ---
                                if (item.hasOwnProperty("showSettings")) {
                                    model.settingsLocked = !item.showSettings;
                                } else if (item.hasOwnProperty("suppressNonVital")) {
                                    model.settingsLocked = item.suppressNonVital;
                                }

                                item.keys = root.keyRects;
                                if (item.hasOwnProperty("maxHeight")) item.maxHeight = 0.7;

                                let plugins = root.activePlugins;
                                if (typeof item.onNoteEvent === "function") {
                                    plugins.push(item);
                                    root.activePlugins = plugins;
                                }
                            }
                            Binding {
                                target: stackLoader.item
                                property: "suppressNonVital"
                                value: model.settingsLocked
                                restoreMode: Binding.RestoreNone
                                when: stackLoader.status === Loader.Ready && stackLoader.item && "suppressNonVital" in stackLoader.item
                            }
                            Binding {
                                target: stackLoader.item
                                property: "showSettings"
                                value: !model.settingsLocked
                                restoreMode: Binding.RestoreNone
                                when: stackLoader.status === Loader.Ready && stackLoader.item && "showSettings" in stackLoader.item
                            }
                            Component.onDestruction: {
                                let plugins = root.activePlugins;
                                let idx = plugins.indexOf(item);
                                if (idx > -1) {
                                    plugins.splice(idx, 1);
                                    root.activePlugins = plugins;
                                }
                            }
                        }
                    }

                    function updateShader() {
                        // Clean up previous temp file
                        if (pluginWrapper._lastTempPath) {
                            backend.deleteTempShader(pluginWrapper._lastTempPath);
                        }

                        if (!model.shaderFile || model.shaderFile === "") {
                            pluginWrapper.shaderComponent = null;
                            return;
                        }

                        let shaderCode = backend.getShaderCode(model.shaderFile, model.shaderParams);
                        if (!shaderCode) return;

                        let tempPath = backend.writeTempShader(shaderCode);
                        if (!tempPath) return;

                        pluginWrapper._lastTempPath = tempPath;

                        let comp = Qt.createComponent(tempPath);

                        if (comp.status === Component.Ready) {
                            pluginWrapper.shaderComponent = comp;
                        } else if (comp.status === Component.Loading) {
                            // Async fallback
                            comp.statusChanged.connect(function() {
                                if (comp.status === Component.Ready) {
                                    pluginWrapper.shaderComponent = comp;
                                } else {
                                    console.error("❌ Async component error: " + comp.errorString());
                                }
                            });
                        } else {
                            console.error("❌ Component error: " + comp.errorString());
                        }
                    }

                    Connections {
                        target: model
                        function onShaderFileChanged() { pluginWrapper.updateShader(); }
                        function onShaderParamsChanged() { pluginWrapper.updateShader(); }
                    }

                    Component.onCompleted: pluginWrapper.updateShader()
                    Text { id: errTxt; anchors.centerIn: parent; color: "red"; visible: false }

                }
            }

        }


        // --- 2. PIANO SECTION ---
        Item {
            id: pianoSection
            SplitView.fillWidth: true
            SplitView.fillHeight: false // Keep piano height stable unless manually dragged
            SplitView.preferredHeight: 250
            SplitView.minimumHeight: 150

            Rectangle {
                anchors.fill: parent; color: "#151515"; z: -1
            }

            // Row {
            //     id: whiteKeysRow; anchors.fill: parent
            //     Repeater {
            //         model: whiteKeys.length
            //         delegate: Rectangle {
            //             id: wKey; width: pianoSection.width / whiteKeys.length; height: pianoSection.height
            //             border.color: "black"; radius: 2; color: pressed ? "darkgray" : "white"
            //             property bool pressed: false; property string note: whiteKeys[index]
            //             Component.onCompleted: root.keyRects[note] = wKey
            //             Text {
            //                 anchors.bottom: parent.bottom; anchors.bottomMargin: 5; anchors.horizontalCenter: parent.horizontalCenter; text: showLabels ? note : ""; color: "black"; font.pixelSize: 10
            //             }
            //             MouseArea {
            //                 anchors.fill: parent
            //                 onPressed: { wKey.pressed = true; root.broadcastNote(wKey.note, true); if (backend) backend.note_on(wKey.note); }
            //                 onReleased: { wKey.pressed = false; root.broadcastNote(wKey.note, false); if (backend) backend.note_off(wKey.note); }
            //             }
            //         }
            //     }
            // }
            // Repeater {
            //     model: blackKeys.length
            //     delegate: Rectangle {
            //         id:
            //             bKey; width: (pianoSection.width / whiteKeys.length) * 0.7; height: pianoSection.height * 0.6; z: 2; radius: 2
            //         color: pressed ? "#333" : "black"; property bool pressed: false; property string note: blackKeys[index]
            //         Component.onCompleted: root.keyRects[note] = bKey
            //         x: {
            //             let blackMap = {"C#": "C", "D#": "D", "F#": "F", "G#": "G", "A#": "A"}
            //             let noteName = note.includes("#") ? note.slice(0, 2) : note.slice(0, 1)
            //             let leftWhite = blackMap[noteName] + note.slice(noteName.length)
            //             let idx = whiteKeys.indexOf(leftWhite)
            //             return idx >= 0 ? (idx + 1) * pianoSection.width / whiteKeys.length - width / 2 : 0
            //         }
            //         MouseArea {
            //             anchors.fill: parent
            //             onPressed: { bKey.pressed = true; if (backend) backend.note_on(bKey.note); root.broadcastNote(bKey.note, true); }
            //             onReleased: { bKey.pressed = false; if (backend) backend.note_off(bKey.note); root.broadcastNote(bKey.note, false); }
            //         }
            //     }
            // }

            Loader {
                id: skinLoader
                anchors.fill: parent
                source: root.pianoSkinSource
                onLoaded: {
                    root.activeSkinItem = item;
                    item.keys = root.keyRects; // Link the global key map

                    // Add to activePlugins list to receive broadcasts
                    let plugins = root.activePlugins;
                    plugins.push(item);
                    root.activePlugins = plugins;
                }
            }

        }



    }

    // ─── Screen Recording ────────────────────────────────────────────────────
    property bool isRecording: false

    // ── Pre-recording dialog ─────────────────────────────────────────────────
    Dialog {
        id: recordingOptionsDialog
        title: "Start Recording"
        modal: true
        anchors.centerIn: parent
        width: 400
        standardButtons: Dialog.NoButton

        background: Rectangle {
            color: "#1a1a1a"; border.color: "#00ffcc"; radius: 8
        }

        contentItem: ColumnLayout {
            spacing: 14
            anchors.margins: 18

            // No plugins loaded → show warning only
            Label {
                visible: workspaceModel.count === 0
                color: "#ff5555"
                font.bold: true
                text: "⚠  No plugins are loaded.\nLoad at least one plugin before recording."
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            // Plugins present → ask about piano
            Label {
                visible: workspaceModel.count > 0
                color: "#ccc"
                text: "Include the piano skin in the recording?"
                font.pixelSize: 14
                Layout.fillWidth: true
            }

            RowLayout {
                visible: workspaceModel.count > 0
                spacing: 10
                Layout.fillWidth: true

                Button {
                    text: "🎹  Yes, include piano"
                    Layout.fillWidth: true
                    onClicked: {
                        root.captureIncludesPiano = true
                        recordingOptionsDialog.close()
                        root.startRecording()
                    }
                }

                Button {
                    text: "🔲  Plugins only"
                    Layout.fillWidth: true
                    onClicked: {
                        root.captureIncludesPiano = false
                        recordingOptionsDialog.close()
                        root.startRecording()
                    }
                }
            }

            Button {
                text: "Cancel"
                Layout.fillWidth: true
                onClicked: recordingOptionsDialog.close()
            }
        }
    }

    // ── 1. Toolbar mask – black bar over header during recording ─────────────
    Rectangle {
        parent: Overlay.overlay
        visible: root.isRecording
        x: 0; y: 0
        width:  root.width
        height: root.header ? root.header.height : 42
        color: "black"
        z: 9998
    }

    // ── 2. Piano section mask – only when user chose "plugins only" ──────────
    Rectangle {
        parent: Overlay.overlay
        visible: root.isRecording && !root.captureIncludesPiano
        x: 0
        y: root.height - pianoSection.height
        width:  root.width
        height: pianoSection.height
        color: "black"
        z: 9998
    }

    // ── 3. Floating Stop button – toolbar is masked, user still needs this ───
    Rectangle {
        parent: Overlay.overlay
        visible: root.isRecording
        z: 9999
        anchors.bottom: parent.bottom
        anchors.right:  parent.right
        anchors.margins: 20
        width: 124; height: 38; radius: 19
        color: "#bb0000"

        SequentialAnimation on opacity {
            loops:   Animation.Infinite
            running: root.isRecording
            NumberAnimation { from: 0.9; to: 0.35; duration: 750 }
            NumberAnimation { from: 0.35; to: 0.9; duration: 750 }
        }

        Row {
            anchors.centerIn: parent; spacing: 8
            Rectangle {
                width: 11; height: 11; radius: 5; color: "white"
                anchors.verticalCenter: parent.verticalCenter
            }
            Label { text: "Stop rec"; color: "white"; font.bold: true; font.pixelSize: 13 }
        }

        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.PointingHandCursor
            onClicked: root.stopRecording()
        }
    }

    // ── Auto-stop when all plugins are removed mid-recording ─────────────────
    Connections {
        target: workspaceModel
        function onCountChanged() {
            if (workspaceModel.count === 0 && root.isRecording) {
                root.stopRecording()
                console.warn("Recording stopped automatically: all plugins were removed.")
            }
        }
    }
    // ─────────────────────────────────────────────────────────────────────────

    // Screen-recording (ScreenCapture/CaptureSession/MediaRecorder) removed
    // for this C++ port: it requires the QtMultimedia module, which isn't
    // available for this project's msvc2022_64 Qt kit (only mingw builds
    // have it installed -- see CMakeLists.txt's Qt6 find_package comment).
    // Unrelated to LEPPF's actual job (mouse-triggered notes, real sound,
    // note events reaching QML visuals, MIDI file playback, the shader-
    // codegen port) -- follow-up work if screen recording is wanted, once a
    // matching QtMultimedia kit is installed. The toolbar/menu Record
    // button and root.isRecording/startRecording()/stopRecording() call
    // sites are left in place (isRecording just always stays false) so this
    // stays a minimal, clearly-marked removal rather than a wider rewrite.
    function startRecording() {
        console.warn("Recording is disabled in this build (QtMultimedia not available).");
    }

    function stopRecording() {
        root.isRecording = false;
    }
    // ─────────────────────────────────────────────────────────────────────────

    Component.onCompleted: {
        console.log("DEBUG: Root Application Loaded");
        if (backend) {
            config = backend.backendConfig; whiteKeys = config.WHITE_KEYS;
            blackKeys = config.BLACK_KEYS.filter(n => n !== ""); keyMap = config.KEYBOARD_BINDINGS; showLabels = config.SHOW_NOTE_LABELS;
        }
        loadShaderLibrary();
    }

    // Keyboard input intentionally removed for the C++ port: mouse-only,
    // via each skin's own MouseArea (see SKINS/DefaultPianoSkin.qml) calling
    // backend.note_on/note_off directly. The original Python/QML app's
    // Keys.onPressed/onReleased block (keyMap-driven virtual-keyboard input)
    // lived here; deliberately not ported.
}