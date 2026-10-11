import QtQuick 6.5
import QtQuick.Controls 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: root
    pluginName: "FractalHeart"
    bgColor: "transparent"

    property var  noteActive88:  new Array(88).fill(false)
    property var  noteHitRate88: new Array(88).fill(0.0)
    property bool webReady:      false
    property real chaos:         0.5
    property real tension:       0.0
    property bool colourMode:    false
    property bool settingsOpen:  false
    property bool suppressNonVital: false
    property bool popupDismissed:   false

    property real poly:    0.0
    property real melody:  0.5
    property int  lastNotePressed: -1

    property int  petalCount:    5
    property int  visibleLevels: 4
    property real nestedScale:   0.36
    property int nestedHeartsM: 1
    property real branchSpread: 0.8
    property bool useDynM: false
    property int dynExprIdx: 0
    property real dynA: 1.0
    property real dynB: 0.0
    property real dynC: 2.0

    function updateDynamicM() {
        if (!useDynM) {
            if (webReady) webView.runJavaScript("setDynamicM(false, '')");
            return;
        }
        var formula = "";
        var inner = "(" + dynA + " * depth + " + dynB + ")";
        if (dynExprIdx === 0) formula = inner + " % " + dynC; // Modulo
        else if (dynExprIdx === 1) formula = "Math.abs(Math.sin(" + inner + ")) * " + dynC; // Sin
        else if (dynExprIdx === 2) formula = "Math.abs(Math.cos(" + inner + ")) * " + dynC; // Cos
        else if (dynExprIdx === 3) formula = "Math.floor(depth / " + dynA + ") % 2 === 0 ? " + dynB + " : " + dynC; // Square Toggle

        if (webReady) webView.runJavaScript("setDynamicM(true, '" + formula + "')");
    }
    property bool useDynSpread: false
    property int  dynSpreadExprIdx: 1 // Default to SIN
    property real dynSpreadA: 1.0
    property real dynSpreadB: 0.0
    property real dynSpreadC: 0.8

    property bool draftUseDynSpread: useDynSpread
    property int  draftDynSpreadExprIdx: dynSpreadExprIdx
    property real draftDynSpreadA: dynSpreadA
    property real draftDynSpreadB: dynSpreadB
    property real draftDynSpreadC: dynSpreadC
    function updateDynamicSpread() {
        if (!useDynSpread) {
            if (webReady) webView.runJavaScript("setDynamicSpread(false, '')");
            return;
        }
        var formula = "";
        var inner = "(" + dynSpreadA + " * depth + " + dynSpreadB + ")";

        // For Sin/Cos, C acts as the baseline overlap, and it oscillates by 0.5 around it.
        if (dynSpreadExprIdx === 0) formula = inner + " % " + dynSpreadC; // Modulo
        else if (dynSpreadExprIdx === 1) formula = "Math.sin(" + inner + ") * 0.5 + " + dynSpreadC; // Sin
        else if (dynSpreadExprIdx === 2) formula = "Math.cos(" + inner + ") * 0.5 + " + dynSpreadC; // Cos
        else if (dynSpreadExprIdx === 3) formula = "Math.floor(depth / " + dynSpreadA + ") % 2 === 0 ? " + dynSpreadB + " : " + dynSpreadC; // Square Toggle

        if (webReady) webView.runJavaScript("setDynamicSpread(true, '" + formula + "')");
    }

    // --- DRAFT PROPERTIES (Used by the UI before applying) ---
    property bool draftColourMode:   colourMode
    property int  draftPetalCount:   petalCount
    property int  draftVisibleLevels: visibleLevels
    property real draftNestedScale:  nestedScale
    property int  draftNestedHeartsM: nestedHeartsM
    property real draftBranchSpread: branchSpread
    property bool draftUseDynM:      useDynM
    property int  draftDynExprIdx:   dynExprIdx
    property real draftDynA:         dynA
    property real draftDynB:         dynB
    property real draftDynC:         dynC

    function applySettings() {
        // 1. Lock in drafts to active properties
        root.colourMode = root.draftColourMode;
        root.petalCount = root.draftPetalCount;
        root.visibleLevels = root.draftVisibleLevels;
        root.nestedScale = root.draftNestedScale;
        root.nestedHeartsM = root.draftNestedHeartsM;
        root.branchSpread = root.draftBranchSpread;
        root.useDynM = root.draftUseDynM;
        root.dynExprIdx = root.draftDynExprIdx;
        root.dynA = root.draftDynA;
        root.dynB = root.draftDynB;
        root.dynC = root.draftDynC;
        root.useDynSpread = root.draftUseDynSpread;
        root.dynSpreadExprIdx = root.draftDynSpreadExprIdx;
        root.dynSpreadA = root.draftDynSpreadA;
        root.dynSpreadB = root.draftDynSpreadB;
        root.dynSpreadC = root.draftDynSpreadC;

        // 2. Batch send to WebGL
        if (root.webReady) {
            // webView.runJavaScript("setSpread(" + root.branchSpread + ")");
            root.updateDynamicM();
            root.updateDynamicSpread();
            webView.runJavaScript("setConfig(" + root.petalCount + "," + root.visibleLevels + "," + root.nestedScale + "," + root.nestedHeartsM + ")");
        }
    }

    function cancelSettings() {
        // Revert drafts back to active properties
        root.draftColourMode = root.colourMode;
        root.draftPetalCount = root.petalCount;
        root.draftVisibleLevels = root.visibleLevels;
        root.draftNestedScale = root.nestedScale;
        root.draftNestedHeartsM = root.nestedHeartsM;
        root.draftBranchSpread = root.branchSpread;
        root.draftUseDynM = root.useDynM;
        root.draftDynExprIdx = root.dynExprIdx;
        root.draftDynA = root.dynA;
        root.draftDynB = root.dynB;
        root.draftDynC = root.dynC;
        root.draftUseDynSpread = root.useDynSpread;
        root.draftDynSpreadExprIdx = root.dynSpreadExprIdx;
        root.draftDynSpreadA = root.dynSpreadA;
        root.draftDynSpreadB = root.dynSpreadB;
        root.draftDynSpreadC = root.dynSpreadC;
    }

    function noteNameToIndex(name) {
        var nm={'C':0,'C#':1,'Db':1,'D':2,'D#':3,'Eb':3,'E':4,'F':5,
                'F#':6,'Gb':6,'G':7,'G#':8,'Ab':8,'A':9,'A#':10,'Bb':10,'B':11}
        var m=name.match(/^([A-G][#b]?)(\d+)$/)
        if(!m) return -1
        return Math.max(0,Math.min(87,(parseInt(m[2])+1)*12+nm[m[1]]-9))
    }

    function onNoteEvent(note, isPressed) {
        var idx=root.noteNameToIndex(note); if(idx<0) return
        var arr=root.noteActive88.slice(); arr[idx]=isPressed; root.noteActive88=arr
        if(isPressed){
            // ---> SEND COLOR TO ENGINE INSTANTLY (ONLY IF COLOURFUL MODE IS ON) <---
            if (root.webReady && root.colourMode) {
                webView.runJavaScript("if(typeof pushColor === 'function') pushColor(" + idx + ");");
            }
            var r2=root.noteHitRate88.slice(); r2[idx]=Math.min(r2[idx]+1,20)
            root.noteHitRate88=r2
            if(root.lastNotePressed>=0){
                var dir=(idx-root.lastNotePressed)/87.0
                root.melody+=(0.5+dir*0.5-root.melody)*0.35
            }
            root.lastNotePressed=idx
        }
    }

    Timer {
        interval: 32; repeat: true; running: root.webReady
        onTriggered: {
            var rates=root.noteHitRate88.slice()
            var totalRate=0, activeNotes=[], bW=0, mW=0, tW=0
            for(var i=0;i<88;i++){
                rates[i]*=0.92; totalRate+=rates[i]
                if(root.noteActive88[i]) activeNotes.push(i)
                if(i<29) bW+=rates[i]; else if(i<59) mW+=rates[i]; else tW+=rates[i]
            }
            root.noteHitRate88=rates
            var sumP=0,sumW=0
            for(var j=0;j<88;j++){
                var w2=rates[j]+(root.noteActive88[j]?0.2:0); sumP+=j*w2; sumW+=w2
            }
            root.chaos+=((sumW>0.01?(sumP/sumW)/87.0:0.5)-root.chaos)*0.04
            var ten=0,disMap=[0,0.9,0.3,0.1,0.2,0.1,1.0,0.1,0.2,0.1,0.3,0.8]
            for(var k=0;k<activeNotes.length-1;k++)
                ten=Math.max(ten,disMap[(activeNotes[k+1]-activeNotes[k])%12]||0)
            root.tension+=(ten-root.tension)*0.06
            root.poly+=(Math.min(activeNotes.length/10.0,1.0)-root.poly)*0.08
            root.melody+=(0.5-root.melody)*0.008
            webView.runJavaScript(
                "setMusicalParams("+root.chaos.toFixed(4)+","+root.tension.toFixed(4)+","+
                totalRate.toFixed(3)+","+bW.toFixed(3)+","+mW.toFixed(3)+","+tW.toFixed(3)+","+
                (root.colourMode ? 1.0 : 0.0)+","+root.melody.toFixed(4)+")")
        }
    }

    Rectangle {
        id:settingsBtn; anchors.top:parent.top; anchors.right:parent.right; anchors.margins:12
        width:36; height:36; radius:18; z:10; visible:!root.suppressNonVital
        color:root.settingsOpen?Qt.rgba(1,1,1,0.18):Qt.rgba(1,1,1,0.07)
        border.color:Qt.rgba(1,1,1,0.15)
        Text{anchors.centerIn:parent;text:"⚙";color:"white";font.pixelSize:16}
        MouseArea {
            anchors.fill: parent
            onClicked: {
                if (!root.settingsOpen) root.cancelSettings(); // Load active state into UI
                root.settingsOpen = !root.settingsOpen;
            }
        }
    }

    Rectangle {
        anchors.top:settingsBtn.bottom; anchors.right:parent.right
        anchors.topMargin:6; anchors.rightMargin:12
        width:220; height:panelCol.height+24; radius:12; z:10
        color:Qt.rgba(0,0,0,0.88); border.color:Qt.rgba(1,1,1,0.1)
        visible:root.settingsOpen&&!root.suppressNonVital
        Column {
            id:panelCol; anchors.top:parent.top; anchors.left:parent.left
            anchors.margins:14; spacing:10; width:parent.width-28

           Text{text:"COLOUR MODE";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
            Rectangle{width:parent.width;height:28;radius:7
                color:root.draftColourMode === false ?"#0d2a1a":Qt.rgba(1,1,1,0.05)
                border.color:root.draftColourMode === false ?"#33ffbb":Qt.rgba(1,1,1,0.1)
                Text{anchors.centerIn:parent;text:"✦ MONOCHROME"
                    color:root.draftColourMode === false ?"#33ffbb":Qt.rgba(1,1,1,0.3);font.pixelSize:10;font.family:"Courier New"}
                MouseArea{anchors.fill:parent;onClicked:root.draftColourMode=false}}
            Rectangle{width:parent.width;height:28;radius:7
                color:root.draftColourMode === true ?"#0d2a1a":Qt.rgba(1,1,1,0.05)
                border.color:root.draftColourMode === true ?"#33ffbb":Qt.rgba(1,1,1,0.1)
                Text{anchors.centerIn:parent;text:"◆ COLOURFUL"
                    color:root.draftColourMode === true ?"#33ffbb":Qt.rgba(1,1,1,0.3);font.pixelSize:10;font.family:"Courier New"}
                MouseArea{anchors.fill:parent;onClicked:root.draftColourMode=true}}

            Text{text:"PETALS (n)";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
            Row{spacing:6
                Repeater{model:[3,4,5,6,7,8]
                    Rectangle{
                        required property int modelData; width:26;height:26;radius:5
                        color:root.draftPetalCount===modelData?"#0d2a1a":Qt.rgba(1,1,1,0.05)
                        border.color:root.draftPetalCount===modelData?"#33ffbb":Qt.rgba(1,1,1,0.1)
                        Text{anchors.centerIn:parent;text:modelData
                            color:root.draftPetalCount===parent.modelData?"#33ffbb":Qt.rgba(1,1,1,0.4)
                            font.pixelSize:10;font.family:"Courier New"}
                        MouseArea{anchors.fill:parent;onClicked: root.draftPetalCount=parent.modelData }
                    }
                }
            }
            Text { text: "NESTED HEARTS (m)"; color: Qt.rgba(1,1,1,0.4); font.pixelSize: 9; font.family: "Courier New" }

            // --- DYNAMIC M TOGGLE ---
            Rectangle {
                width: parent.width; height: 24; radius: 5
                color: root.draftUseDynM ? "#0d2a1a" : Qt.rgba(1,1,1,0.05)
                border.color: root.draftUseDynM ? "#33ffbb" : Qt.rgba(1,1,1,0.1)
                Text { anchors.centerIn: parent; text: root.draftUseDynM ? "DYNAMIC [ f(depth) ]" : "STATIC [ constant ]"; color: root.draftUseDynM ? "#33ffbb" : Qt.rgba(1,1,1,0.4); font.pixelSize: 10; font.family: "Courier New" }
                MouseArea { anchors.fill: parent; onClicked: root.draftUseDynM = !root.draftUseDynM }
            }

            // --- ANIMATED ROW SWAP CONTAINER ---
            Item {
                width: parent.width
                height: 26

                // STATIC M ROW
                Row {
                    anchors.fill: parent
                    spacing: 6
                    opacity: root.draftUseDynM ? 0.0 : 1.0
                    visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: 200 } }
                    Repeater {
                        model: [1, 2, 3, 4]
                        Rectangle {
                            required property int modelData
                            width: 26; height: 26; radius: 5
                            color: root.draftNestedHeartsM === modelData ? "#0d2a1a" : Qt.rgba(1,1,1,0.05)
                            border.color: root.draftNestedHeartsM === modelData ? "#33ffbb" : Qt.rgba(1,1,1,0.1)
                            Text {
                                anchors.centerIn: parent; text: modelData
                                color: root.draftNestedHeartsM === parent.modelData ? "#33ffbb" : Qt.rgba(1,1,1,0.4)
                                font.pixelSize: 10; font.family: "Courier New"
                            }
                            MouseArea { anchors.fill: parent; onClicked: root.draftNestedHeartsM = parent.modelData }
                        }
                    }
                }

                // DYNAMIC M BUILDER ROW
                Row {
                    anchors.fill: parent
                    spacing: 4
                    opacity: root.draftUseDynM ? 1.0 : 0.0
                    visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: 200 } }

                    Rectangle {
                        width: 36; height: 26; radius: 5; color: "#0d2a1a"; border.color: "#33ffbb"
                        Text { anchors.centerIn: parent; text: ["MOD", "SIN", "COS", "SQR"][root.draftDynExprIdx]; color: "#33ffbb"; font.pixelSize: 10; font.family: "Courier New" }
                        MouseArea { anchors.fill: parent; onClicked: root.draftDynExprIdx = (root.draftDynExprIdx + 1) % 4 }
                    }
                    Text { text: " A:"; color: Qt.rgba(1,1,1,0.4); font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                    Rectangle {
                        width: 26; height: 26; radius: 5; color: Qt.rgba(1,1,1,0.05); border.color: Qt.rgba(1,1,1,0.1)
                        TextInput { anchors.fill: parent; text: root.draftDynA.toString(); color: "white"; font.pixelSize: 10; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; selectByMouse: true; onEditingFinished: root.draftDynA = parseFloat(text) || 1.0 }
                    }
                    Text { text: " B:"; color: Qt.rgba(1,1,1,0.4); font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                    Rectangle {
                        width: 26; height: 26; radius: 5; color: Qt.rgba(1,1,1,0.05); border.color: Qt.rgba(1,1,1,0.1)
                        TextInput { anchors.fill: parent; text: root.draftDynB.toString(); color: "white"; font.pixelSize: 10; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; selectByMouse: true; onEditingFinished: root.draftDynB = parseFloat(text) || 0.0 }
                    }
                    Text { text: " C:"; color: Qt.rgba(1,1,1,0.4); font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                    Rectangle {
                        width: 26; height: 26; radius: 5; color: Qt.rgba(1,1,1,0.05); border.color: Qt.rgba(1,1,1,0.1)
                        TextInput { anchors.fill: parent; text: root.draftDynC.toString(); color: "white"; font.pixelSize: 10; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; selectByMouse: true; onEditingFinished: root.draftDynC = parseFloat(text) || 2.0 }
                    }
                }
            }
            // --------------------------

            // Text { text: "BRANCH SPREAD: " + root.draftBranchSpread.toFixed(2); color: Qt.rgba(1,1,1,0.4); font.pixelSize: 9; font.family: "Courier New" }
            // Slider {
            //     from: 0.2; to: 2.0; stepSize: 0.01; value: root.draftBranchSpread; width: parent.width
            //     onMoved: { root.draftBranchSpread = value }
            // }
            Text { text: "BRANCH SPREAD"; color: Qt.rgba(1,1,1,0.4); font.pixelSize: 9; font.family: "Courier New" }

            // --- DYNAMIC SPREAD TOGGLE ---
            Rectangle {
                width: parent.width; height: 24; radius: 5
                color: root.draftUseDynSpread ? "#0d2a1a" : Qt.rgba(1,1,1,0.05)
                border.color: root.draftUseDynSpread ? "#33ffbb" : Qt.rgba(1,1,1,0.1)
                Text { anchors.centerIn: parent; text: root.draftUseDynSpread ? "DYNAMIC [ f(depth) ]" : "STATIC [ constant ]"; color: root.draftUseDynSpread ? "#33ffbb" : Qt.rgba(1,1,1,0.4); font.pixelSize: 10; font.family: "Courier New" }
                MouseArea { anchors.fill: parent; onClicked: root.draftUseDynSpread = !root.draftUseDynSpread }
            }

            // --- ANIMATED SPREAD SWAP CONTAINER ---
            Item {
                width: parent.width
                height: 26

                // STATIC SPREAD SLIDER
                Row {
                    anchors.fill: parent
                    opacity: root.draftUseDynSpread ? 0.0 : 1.0
                    visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: 200 } }
                    Slider {
                        from: 0.2; to: 2.0; stepSize: 0.01; value: root.draftBranchSpread; width: parent.width
                        onMoved: root.draftBranchSpread = value
                    }
                }

                // DYNAMIC SPREAD BUILDER ROW
                Row {
                    anchors.fill: parent
                    spacing: 4
                    opacity: root.draftUseDynSpread ? 1.0 : 0.0
                    visible: opacity > 0
                    Behavior on opacity { NumberAnimation { duration: 200 } }

                    Rectangle {
                        width: 36; height: 26; radius: 5; color: "#0d2a1a"; border.color: "#33ffbb"
                        Text { anchors.centerIn: parent; text: ["MOD", "SIN", "COS", "SQR"][root.draftDynSpreadExprIdx]; color: "#33ffbb"; font.pixelSize: 10; font.family: "Courier New" }
                        MouseArea { anchors.fill: parent; onClicked: root.draftDynSpreadExprIdx = (root.draftDynSpreadExprIdx + 1) % 4 }
                    }
                    Text { text: " A:"; color: Qt.rgba(1,1,1,0.4); font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                    Rectangle {
                        width: 26; height: 26; radius: 5; color: Qt.rgba(1,1,1,0.05); border.color: Qt.rgba(1,1,1,0.1)
                        TextInput { anchors.fill: parent; text: root.draftDynSpreadA.toString(); color: "white"; font.pixelSize: 10; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; selectByMouse: true; onEditingFinished: root.draftDynSpreadA = parseFloat(text) || 1.0 }
                    }
                    Text { text: " B:"; color: Qt.rgba(1,1,1,0.4); font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                    Rectangle {
                        width: 26; height: 26; radius: 5; color: Qt.rgba(1,1,1,0.05); border.color: Qt.rgba(1,1,1,0.1)
                        TextInput { anchors.fill: parent; text: root.draftDynSpreadB.toString(); color: "white"; font.pixelSize: 10; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; selectByMouse: true; onEditingFinished: root.draftDynSpreadB = parseFloat(text) || 0.0 }
                    }
                    Text { text: " C:"; color: Qt.rgba(1,1,1,0.4); font.pixelSize: 10; anchors.verticalCenter: parent.verticalCenter }
                    Rectangle {
                        width: 26; height: 26; radius: 5; color: Qt.rgba(1,1,1,0.05); border.color: Qt.rgba(1,1,1,0.1)
                        TextInput { anchors.fill: parent; text: root.draftDynSpreadC.toString(); color: "white"; font.pixelSize: 10; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; selectByMouse: true; onEditingFinished: root.draftDynSpreadC = parseFloat(text) || 0.8 }
                    }
                }
            }

            Text{text:"VISIBLE LEVELS";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
            Text{text:"(depth shown at once while diving)";color:Qt.rgba(1,1,1,0.25);font.pixelSize:8;font.family:"Courier New"}
            Row{spacing:6
                Repeater{model:[2,3,4,5,6]
                    Rectangle{
                        required property int modelData; width:26;height:26;radius:5
                        color:root.draftVisibleLevels===modelData?"#0d2a1a":Qt.rgba(1,1,1,0.05)
                        border.color:root.draftVisibleLevels===modelData?"#33ffbb":Qt.rgba(1,1,1,0.1)
                        Text{anchors.centerIn:parent;text:modelData
                            color:root.draftVisibleLevels===parent.modelData?"#33ffbb":Qt.rgba(1,1,1,0.4)
                            font.pixelSize:10;font.family:"Courier New"}
                        MouseArea{anchors.fill:parent;onClicked: root.draftVisibleLevels=parent.modelData }
                    }
                }
            }

            Text{text:"NESTED SCALE: "+root.draftNestedScale.toFixed(2)
                color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
            Slider{from:0.15;to:0.55;stepSize:0.01;value:root.draftNestedScale;width:parent.width
                onMoved:{ root.draftNestedScale=value }
            }

            // --- APPLY & CANCEL BUTTONS ---
            Row {
                spacing: 10
                anchors.horizontalCenter: parent.horizontalCenter

                Rectangle {
                    width: 80; height: 28; radius: 7
                    color: cancelArea.containsMouse ? "#4a1a1a" : "#2a0d0d"
                    border.color: "#ff3333"
                    Behavior on color { ColorAnimation { duration: 80 } }
                    Text { anchors.centerIn: parent; text: "CANCEL ✗"; color: "#ff3333"; font.pixelSize: 10; font.family: "Courier New" }
                    MouseArea {
                        id: cancelArea; anchors.fill: parent; hoverEnabled: true
                        onClicked: { root.cancelSettings(); root.settingsOpen = false; }
                    }
                }

                Rectangle {
                    width: 80; height: 28; radius: 7
                    color: applyArea.containsMouse ? "#1a4a2a" : "#0d2a1a"
                    border.color: "#33ffbb"
                    Behavior on color { ColorAnimation { duration: 80 } }
                    Text { anchors.centerIn: parent; text: "APPLY ✓"; color: "#33ffbb"; font.pixelSize: 10; font.family: "Courier New" }
                    MouseArea {
                        id: applyArea; anchors.fill: parent; hoverEnabled: true
                        onClicked: { root.applySettings(); root.settingsOpen = false; }
                    }
                }
            }

            Text{text:"ch:"+root.chaos.toFixed(2)+" te:"+root.tension.toFixed(2)+"\npo:"+root.poly.toFixed(2)+" me:"+root.melody.toFixed(2)
                color:Qt.rgba(1,1,1,0.22);font.pixelSize:9;font.family:"Courier New"}
        }
    }

    Rectangle{
        id:popup; anchors.centerIn:parent; width:380
        height:Math.min(popupTxt.implicitHeight+80,parent.height*0.8)
        radius:16; z:999; color:Qt.rgba(0,0,0,0.92); border.color:Qt.rgba(1,1,1,0.12)
        visible:!root.suppressNonVital&&!root.popupDismissed
        ScrollView{
            anchors.top:parent.top; anchors.left:parent.left; anchors.right:parent.right
            anchors.bottom:okBtn.top; anchors.margins:16; anchors.bottomMargin:8
            clip:true; ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
            Text{id:popupTxt;width:348
                text:"Fractal Heart Flower\n\nInfinitely recursive parametric hearts. Zooms forever deeper.\n\nVisible Levels = depth shown at once. Playing dives and spins. Stop — spin coasts, zoom slows. Bass left, treble right."
                color:Qt.rgba(1,1,1,0.75);font.pixelSize:12;font.family:"Courier New"
                wrapMode:Text.WordWrap;horizontalAlignment:Text.AlignHCenter}
        }
        Rectangle{
            id:okBtn; anchors.horizontalCenter:parent.horizontalCenter
            anchors.bottom:parent.bottom; anchors.bottomMargin:16
            width:80;height:28;radius:14
            color:okma2.containsMouse?"#1a4a2a":"#0d2a1a"; border.color:"#33ffbb"
            Behavior on color{ColorAnimation{duration:80}}
            Text{anchors.centerIn:parent;text:"OK ✓";color:"#33ffbb";font.pixelSize:11;font.family:"Courier New"}
            MouseArea{id:okma2;anchors.fill:parent;hoverEnabled:true;onClicked:root.popupDismissed=true}
        }
    }

    WebEngineView {
        id:webView; anchors.fill:parent; backgroundColor: "transparent" //backgroundColor:"black"
        onJavaScriptConsoleMessage: (lvl, msg, line, src) => {
            if (msg === "DYN_M_ERROR") {
                root.useDynM = false;
                popupTxt.text = "Math Error!\n\nThe formula generated an invalid result. Safely reverted to Static M mode.";
                root.popupDismissed = false; // Show popup
            } else if (msg === "DYN_SPREAD_ERROR") {
                root.useDynSpread = false;
                popupTxt.text = "Math Error!\nThe formula generated an invalid result. Reverted to Static Spread mode.";
                root.popupDismissed = false;
            } else {
                console.log("JS["+line+"]:"+msg)
            }
        }
        onLoadingChanged:(req)=>{
            if(req.status===WebEngineView.LoadSucceededStatus){
                root.webReady=true
                // webView.runJavaScript("init("+root.petalCount+","+root.visibleLevels+","+root.nestedScale+")")
                root.applySettings(); // <--- THIS KICKSTARTS THE FRACTAL ON LOAD!
            }
        }
        Component.onCompleted: loadHtml(root.html,"")
    }

    property string html: ""
    Component.onCompleted: {
        var h=[]
        h.push("<!DOCTYPE html><html><head>")
        // h.push("<style>*{margin:0;padding:0}body{background:#000;overflow:hidden}</style>")
        // Change background:#000 to background:transparent
        h.push("<style>*{margin:0;padding:0}body{background:transparent;overflow:hidden}</style>")
        h.push("</head><body><canvas id='c'></canvas><script>")
        h.push("(function(){")
        h.push("'use strict';")
        h.push("var canvas=document.getElementById('c');")
        h.push("canvas.width=window.innerWidth||800;")
        h.push("canvas.height=window.innerHeight||600;")
        // h.push("var gl=canvas.getContext('webgl',{antialias:true,alpha:false});")
        h.push("var gl=canvas.getContext('webgl',{antialias:true,alpha:true});")
        h.push("if(!gl){document.body.innerHTML='<p style=\"color:red;padding:20px\">WebGL unavailable</p>';return;}")
        h.push("function mkShader(t,s){var sh=gl.createShader(t);gl.shaderSource(sh,s);gl.compileShader(sh);if(!gl.getShaderParameter(sh,gl.COMPILE_STATUS)){console.error(gl.getShaderInfoLog(sh));return null;}return sh;}")
        h.push("var prog=gl.createProgram();")
        h.push("gl.attachShader(prog,mkShader(gl.VERTEX_SHADER,'attribute vec2 aP;uniform mat3 uM;uniform vec2 uA;void main(){vec3 p=uM*vec3(aP,1.0);gl_Position=vec4(p.x*uA.x,p.y*uA.y,0.0,1.0);}'));")
        h.push("gl.attachShader(prog,mkShader(gl.FRAGMENT_SHADER,'precision mediump float;uniform vec4 uC;void main(){gl_FragColor=uC;}'));")
        h.push("gl.linkProgram(prog);")
        h.push("if(!gl.getProgramParameter(prog,gl.LINK_STATUS)){console.error('Link fail');return;}")
        h.push("gl.useProgram(prog);")
        h.push("var locP=gl.getAttribLocation(prog,'aP');")
        h.push("var locM=gl.getUniformLocation(prog,'uM');")
        h.push("var locA=gl.getUniformLocation(prog,'uA');")
        h.push("var locC=gl.getUniformLocation(prog,'uC');")
        // h.push("gl.clearColor(0,0,0,1);")
        h.push("gl.clearColor(0,0,0,0);")
        h.push("gl.enable(gl.BLEND);gl.blendFunc(gl.SRC_ALPHA,gl.ONE_MINUS_SRC_ALPHA);")
        h.push("gl.viewport(0,0,canvas.width,canvas.height);")
        h.push("gl.enableVertexAttribArray(locP);")
        h.push("function hxy(t,sz,inv,sq){")
        h.push("  var s=Math.sin(t);")
        h.push("  var x=16*s*s*s*sq*sz*0.02;")
        h.push("  var y=(13*Math.cos(t)-5*Math.cos(2*t)-2*Math.cos(3*t)-Math.cos(4*t))*sz*0.02;")
        h.push("  return inv?[x,-y]:[x,y];")
        h.push("}")
        h.push("var canonVBO=null,canonCount=0;")
        h.push("function buildCanonVBO(sq,inv){")
        h.push("  var segs=[];")
        h.push("  var ppx=NaN,ppy=NaN;")
        h.push("  for(var i=0;i<=100;i++){")
        h.push("    var p=hxy(i/100*6.28318,1,inv,sq);")
        h.push("    if(!isNaN(ppx))segs.push(ppx,ppy,p[0],p[1]);")
        h.push("    ppx=p[0];ppy=p[1];")
        h.push("  }")
        h.push("  var p0=hxy(0,1,inv,sq);")
        h.push("  if(!isNaN(ppx))segs.push(ppx,ppy,p0[0],p0[1]);")
        h.push("  var buf=gl.createBuffer();")
        h.push("  gl.bindBuffer(gl.ARRAY_BUFFER,buf);")
        h.push("  gl.bufferData(gl.ARRAY_BUFFER,new Float32Array(segs),gl.STATIC_DRAW);")
        h.push("  gl.bindBuffer(gl.ARRAY_BUFFER,null);")
        h.push("  return {vbo:buf,count:segs.length/2};")
        h.push("}")
        h.push("var canonNorm=null,canonInv=null;")
        h.push("var chainCache=[];")
        h.push("var gSpread = 0.8;")

        // --- 88-COLOR TIME MACHINE ---
        h.push("var futureColors = [];")
        h.push("function hslToRgb(h, s, l) {")
        h.push("  var r, g, b; if(s==0){ r=g=b=l; }else{")
        h.push("  var hue2rgb=function(p,q,t){if(t<0)t+=1;if(t>1)t-=1;if(t<1/6)return p+(q-p)*6*t;if(t<1/2)return q;if(t<2/3)return p+(q-p)*(2/3-t)*6;return p;};")
        h.push("  var q=l<0.5?l*(1+s):l+s-l*s; var p=2*l-q;")
        h.push("  r=hue2rgb(p,q,h+1/3); g=hue2rgb(p,q,h); b=hue2rgb(p,q,h-1/3); }")
        h.push("  return [r, g, b];")
        h.push("}")
        h.push("window.pushColor = function(idx) {")
        h.push("  if(typeof gCol !== 'undefined' && gCol < 0.5) return;") // Strict abort for Monochrome
        h.push("  var hue = idx / 87.0;")
        h.push("  futureColors.push(hslToRgb(hue, 1.0, 0.5));")
        h.push("};")
        // --- ADD THIS NEW BLOCK ---
        h.push("function getPetalColor(d, i, maxI) {")
        // d*0.27 shifts the color between parent and child. i/maxI spaces out the siblings perfectly!
        h.push("  var hue = ((d * 0.27) + (i / Math.max(1, maxI))) % 1.0;")
        h.push("  return hslToRgb(hue, 0.9, 0.5);")
        h.push("}")

        h.push("var gUseDynM = false;")
        h.push("var gDynFunc = function(depth) { return 1; };")
        h.push("window.setDynamicM = function(isActive, formulaStr) {")
        h.push("  gUseDynM = isActive;")
        h.push("  if (!isActive) { chainCache = []; ensureChain(ring[ring.length-1] ? ring[ring.length-1].depth + 2 : 5); return; }")
        h.push("  try {")
        h.push("    var testFunc = new Function('depth', 'var m = ' + formulaStr + '; return Math.max(1, Math.round(m));');")
        h.push("    if (isNaN(testFunc(1))) throw new Error('NaN');")
        h.push("    gDynFunc = testFunc;")
        h.push("    chainCache = []; ensureChain(ring[ring.length-1] ? ring[ring.length-1].depth + 2 : 5);")
        h.push("  } catch(e) { console.error('DYN_M_ERROR'); }")
        h.push("};")
        h.push("var gUseDynSpread = false;")
        h.push("var gDynSpreadFunc = function(depth) { return 0.8; };")
        h.push("window.setDynamicSpread = function(isActive, formulaStr) {")
        h.push("  gUseDynSpread = isActive;")
        h.push("  if (!isActive) { chainCache = []; ensureChain(ring[ring.length-1] ? ring[ring.length-1].depth + 2 : 5); return; }")
        h.push("  try {")
        // We clamp the spread between 0.0 and 3.0 to prevent visual explosions
        h.push("    var testFunc = new Function('depth', 'var s = ' + formulaStr + '; return Math.max(0.0, Math.min(3.0, s));');")
        h.push("    if (isNaN(testFunc(1))) throw new Error('NaN');")
        h.push("    gDynSpreadFunc = testFunc;")
        h.push("    chainCache = []; ensureChain(ring[ring.length-1] ? ring[ring.length-1].depth + 2 : 5);")
        h.push("  } catch(e) { console.error('DYN_SPREAD_ERROR'); }")
        h.push("};")
        h.push("var chainXSq=1,chainNS=0.36;")
        h.push("var gMult=1, lockedBranch=0, zoomPath=[];") // Added for m-mode
        h.push("var globalBaseAng = 0;") // Tracks the infinite zig-zag tilt
        h.push("function resetChain(n,ns){")
        h.push("  chainCache=[]; globalBaseAng=0;")
        h.push("  chainXSq=n<=2?1:Math.sin(Math.PI/n);")
        h.push("  chainNS=ns;")
        h.push("  if(canonNorm){gl.deleteBuffer(canonNorm.vbo);}")
        h.push("  if(canonInv){gl.deleteBuffer(canonInv.vbo);}")
        h.push("  canonNorm=buildCanonVBO(chainXSq,false);")
        h.push("  canonInv=buildCanonVBO(chainXSq,true);")
        h.push("}")
        h.push("function ensureChain(d){")
        h.push("  if(chainCache.length>d)return;")
        h.push("  if(chainCache.length===0){")
        h.push("    var my=Infinity;")
        h.push("    for(var i=0;i<=200;i++){var p=hxy(i/200*6.28318,1,false,chainXSq);if(p[1]<my)my=p[1];}")
        // h.push("    chainCache.push({cx:0,cy:-my,sz:1,inv:false,ang: globalBaseAng});") // Origin inherits the tilt!
        h.push("    chainCache.push({cx:0,cy:-my,sz:1,inv:false,ang: globalBaseAng, col:[1,1,1]});")
        h.push("  }")
        h.push("  while(chainCache.length<=d){")
        h.push("    var prev=chainCache[chainCache.length-1];")
        h.push("    var branch = zoomPath[chainCache.length-1] || 0;") // Read chosen path
        // h.push("    var spread = typeof gSpread !== 'undefined' ? gSpread : 0.8;;") // How wide children branch out
        h.push("    var spread = gUseDynSpread ? gDynSpreadFunc(chainCache.length-1) : (typeof gSpread !== 'undefined' ? gSpread : 0.8);")
        // h.push("    var cAng = prev.ang + (branch - (gMult-1)/2) * spread;")
        h.push("    var currentM = gUseDynM ? gDynFunc(chainCache.length) : gMult;")
        h.push("    var cAng = prev.ang + (branch - (currentM-1)/2) * spread;")
        h.push("    var tip=hxy(0,prev.sz,prev.inv,chainXSq);")
        h.push("    var tx = prev.cx + tip[0]*Math.cos(prev.ang) - tip[1]*Math.sin(prev.ang);")
        h.push("    var ty = prev.cy + tip[0]*Math.sin(prev.ang) + tip[1]*Math.cos(prev.ang);")
        h.push("    var cSz=prev.sz*chainNS;")
        h.push("    var dip=hxy(3.14159265,cSz,!prev.inv,chainXSq);")
        h.push("    var cx = tx - (dip[0]*Math.cos(cAng) - dip[1]*Math.sin(cAng));")
        h.push("    var cy = ty - (dip[0]*Math.sin(cAng) + dip[1]*Math.cos(cAng));")
        // h.push("    chainCache.push({cx:cx,cy:cy,sz:cSz,inv:!prev.inv,ang:cAng});")
        // h.push("    var tCol = futureColors.length > 0 ? futureColors.shift() : hslToRgb(Math.random(), 1.0, 0.5);")
        // h.push("    chainCache.push({cx:cx,cy:cy,sz:cSz,inv:!prev.inv,ang:cAng, col:tCol});")
        h.push("    var tCol = null;")
        h.push("    if (typeof gCol !== 'undefined' && gCol >= 0.5 && futureColors.length > 0) {")
        h.push("        tCol = futureColors.shift();") // Only assign if we have a played note!
        h.push("    }")
        h.push("    chainCache.push({cx:cx,cy:cy,sz:cSz,inv:!prev.inv,ang:cAng, col:tCol});")
        h.push("  }")
        h.push("}")

        h.push("function buildLevelData(n, depth, prevLevel) {")
        h.push("  var petals = [];")
        // h.push("  var m = typeof gMult !== 'undefined' ? gMult : 1;")
        h.push("  var m = gUseDynM ? gDynFunc(depth) : (typeof gMult !== 'undefined' ? gMult : 1);")
        h.push("  ensureChain(depth); var st = chainCache[depth];")

        h.push("  if (depth === 0 || !prevLevel || !prevLevel.petals || prevLevel.petals.length === 0) {")
        h.push("    for (var pi = 0; pi < n; pi++) {")
        h.push("      var rotAng = 2 * Math.PI * pi / n;")
        h.push("      var c = Math.cos(rotAng), s = Math.sin(rotAng);")
        h.push("      var wx = st.cx * c - st.cy * s;")
        h.push("      var wy = st.cx * s + st.cy * c;")
        h.push("      var pAng = (st.ang||0) + rotAng;")
        h.push("      var p0 = hxy(0, st.sz, st.inv, chainXSq);")
        h.push("      var tx = wx + p0[0]*Math.cos(pAng) - p0[1]*Math.sin(pAng);")
        h.push("      var ty = wy + p0[0]*Math.sin(pAng) + p0[1]*Math.cos(pAng);")
        // h.push("      var isT = (pi === lockedSel);") // Mark the root of our chosen path
        // h.push("      petals.push({cx: wx, cy: wy, sz: st.sz, inv: st.inv, ang: pAng, tipx: tx, tipy: ty, isTracked: isT, div: isT ? 0 : 1});")
        // h.push("      var isT = (pi === lockedSel);")
        // h.push("      var pCol = [1,1,1];")
        // h.push("      if (typeof gCol !== 'undefined' && gCol >= 0.5) {")
        // h.push("          pCol = isT ? (st.col||[1,1,1]) : hslToRgb(Math.random(), 0.8, 0.4);")
        // h.push("      }")
        // h.push("      petals.push({cx: wx, cy: wy, sz: st.sz, inv: st.inv, ang: pAng, tipx: tx, tipy: ty, isTracked: isT, div: isT ? 0 : 1, col: pCol});")
        // h.push("      var isT = (pi === lockedSel);")
        // h.push("      var pCol = isT ? (st.col||[1,1,1]) : hslToRgb(Math.random(), 0.8, 0.4);")
        // h.push("      petals.push({cx: wx, cy: wy, sz: st.sz, inv: st.inv, ang: pAng, tipx: tx, tipy: ty, isTracked: isT, div: isT ? 0 : 1, col: pCol});")
        h.push("      var isT = (pi === lockedSel);")
        h.push("      var pCol = null;")
        h.push("      if (typeof gCol !== 'undefined' && gCol >= 0.5) {")
        h.push("          pCol = isT ? (st.col || null) : hslToRgb(Math.random(), 0.8, 0.4);")
        h.push("      }")
        h.push("      petals.push({cx: wx, cy: wy, sz: st.sz, inv: st.inv, ang: pAng, tipx: tx, tipy: ty, isTracked: isT, div: isT ? 0 : 1, col: pCol});")
        h.push("    }")
        h.push("  } else {")
        // h.push("    var cSz = prevLevel.petals[0].sz * chainNS;")
        // h.push("    var cInv = !prevLevel.petals[0].inv;")
        h.push("    var fallbackP = prevLevel.petals[0] || {sz: 1, inv: false};") // <-- Safety Net for GPU Lag!
        h.push("    var cSz = fallbackP.sz * chainNS;")
        h.push("    var cInv = !fallbackP.inv;")
        // h.push("    var spread = typeof gSpread !== 'undefined' ? gSpread : 0.8;;")
        h.push("    var spread = gUseDynSpread ? gDynSpreadFunc(depth) : (typeof gSpread !== 'undefined' ? gSpread : 0.8);")
        h.push("    var d0 = hxy(Math.PI, cSz, cInv, chainXSq);")
        h.push("    var limitSq = (10.0 / (typeof camZ !== 'undefined' ? camZ : 1)); limitSq *= limitSq;")
        h.push("    for (var i = 0; i < prevLevel.petals.length; i++) {")
        h.push("      var p = prevLevel.petals[i];")
        h.push("      var dx = p.tipx - camX, dy = p.tipy - camY;")
        h.push("      if (!p.isTracked && (dx*dx + dy*dy) > limitSq) continue;")
        h.push("      if (!p.isTracked && p.div >= 5) continue;")
        h.push("      for (var j = 0; j < m; j++) {")
        h.push("        var cAng = p.ang + (j - (m-1)/2) * spread;")
        h.push("        var cc = Math.cos(cAng), cs = Math.sin(cAng);")
        h.push("        var cx = p.tipx - (d0[0]*cc - d0[1]*cs);")
        h.push("        var cy = p.tipy - (d0[0]*cs + d0[1]*cc);")
        h.push("        var cp0 = hxy(0, cSz, cInv, chainXSq);")
        h.push("        var tx = cx + cp0[0]*cc - cp0[1]*cs;")
        h.push("        var ty = cy + cp0[0]*cs + cp0[1]*cc;")
        h.push("        var targetJ = typeof zoomPath[depth-1] !== 'undefined' ? zoomPath[depth-1] : lockedBranch;")
        // h.push("        petals.push({cx: cx, cy: cy, sz: cSz, inv: cInv, ang: cAng, tipx: tx, tipy: ty, isTracked: childTracked, div: childDiv});")
        // h.push("        var childTracked = (p.isTracked && j === targetJ);")
        // h.push("        var childDiv = childTracked ? 0 : p.div + 1;")
        // h.push("        var pCol = childTracked ? (chainCache[depth]?chainCache[depth].col:[1,1,1]) : hslToRgb(Math.random(), 0.8, 0.4);")
        // h.push("        petals.push({cx: cx, cy: cy, sz: cSz, inv: cInv, ang: cAng, tipx: tx, tipy: ty, isTracked: childTracked, div: childDiv, col: pCol});")
        h.push("        var childTracked = (p.isTracked && j === targetJ);")
        h.push("        var childDiv = childTracked ? 0 : p.div + 1;")
        h.push("        var pCol = null;")
        h.push("        if (typeof gCol !== 'undefined' && gCol >= 0.5) {")
        h.push("            pCol = childTracked ? (chainCache[depth] ? chainCache[depth].col : null) : hslToRgb(Math.random(), 0.8, 0.4);")
        h.push("        }")
        h.push("        petals.push({cx: cx, cy: cy, sz: cSz, inv: cInv, ang: cAng, tipx: tx, tipy: ty, isTracked: childTracked, div: childDiv, col: pCol});")
        h.push("      }")
        h.push("    }")
        h.push("  }")
        h.push("  return {depth: depth, petals: petals};")
        h.push("}")
        h.push("var gN=5,gVIS=4,gNS=0.36,gMult=1,SS=0.18;")
        h.push("var ring=[];")           // array of level data objects
        h.push("var windowBase=0;")      // depth of ring[0]
        h.push("var pendingLevel=null;") // pre-built level data waiting to add to ring
        h.push("var prebuiltLevel=null;")
        h.push("var uploadReady=false;")
        h.push("var depthColors=[[1,1,1],[1,0.35,0.55],[0.35,0.65,1],[0.35,1,0.55],[1,0.75,0.15],[0.75,0.35,1]];")
        h.push("var spinA=0,mom=0,sDir=0;")
        h.push("var MDEC=0.97,MMAX=0.022,MPUSH=0.0006;")
        h.push("var zProg=0,zoomMom=0;")
        h.push("var ZOOM_DECAY=0.96,ZOOM_MAX=0.035,ZOOM_PUSH=0.0012;")
        h.push("var camX=0,camY=0,camZ=1;")
        h.push("var lockedSel=0;")
        h.push("var zoomPath = [];"); // Stores the 'choice' made at each depth
        h.push("var gCh=0.5,gTe=0,gRate=0,gB=0,gM=0,gT=0,gCol=0,gMel=0.5;")
        h.push("window.setMusicalParams=function(ch,te,rate,b,m,t,col,mel){")
        h.push("  gCh=+ch;gTe=+te;gRate=+rate;gB=+b;gM=+m;gT=+t;gCol=+col;gMel=+mel;")
        h.push("};")
        h.push("function doInit(n,vis,ns,m){")
        h.push("  gN=n;gVIS=vis;gNS=ns;zoomPath=[];gMult=m||1;")
        h.push("  ring=[];windowBase=0;pendingLevel=null;prebuiltLevel=null;uploadReady=false;")
        h.push("  resetChain(n,ns);")
        h.push("  for(var d=0;d<=vis+1;d++) ring.push(buildLevelData(n, d, d==0 ? null : ring[d-1]));")
        h.push("  var d0=vis+2; pendingLevel=buildLevelData(n, d0, ring[ring.length-1]);")
        h.push("  var d1=vis+3; prebuiltLevel=buildLevelData(n, d1, pendingLevel);")
        h.push("  zProg=0;zoomMom=0;camX=0;camY=0;lockedSel=0;spinA=0;mom=0;sDir=0;")
        h.push("}")
        h.push("window.init=function(n,vis,ns,m){doInit(n,vis,ns,m);};")
        h.push("window.setConfig=function(n,vis,ns,m){doInit(n,vis,ns,m);};")
        h.push("window.setSpread = function(val) { gSpread = +val; chainCache = []; ensureChain(ring[ring.length-1] ? ring[ring.length-1].depth + 2 : 5); };")
        h.push("var matBuf=new Float32Array(9);")
        h.push("function drawHeart(camZ, spinAng, tilt, petal, camX, camY, aspect, br) {");
        h.push("  var sc = camZ * petal.sz * SS;");
        h.push("  var ang = spinAng + tilt + petal.ang;");
        h.push("  var ca = Math.cos(ang), sa = Math.sin(ang);");
        h.push("  var dx = petal.cx - camX;");
        h.push("  var dy = petal.cy - camY;");
        h.push("  var gca = Math.cos(spinAng + tilt), gsa = Math.sin(spinAng + tilt);");
        h.push("  var tx = (dx * gca - dy * gsa) * camZ * SS;");
        h.push("  var ty = (dx * gsa + dy * gca) * camZ * SS;");
        h.push("  matBuf[0]=ca*sc; matBuf[1]=sa*sc; matBuf[2]=0;");
        h.push("  matBuf[3]=-sa*sc; matBuf[4]=ca*sc; matBuf[5]=0;");
        h.push("  matBuf[6]=tx; matBuf[7]=ty; matBuf[8]=1;");
        h.push("  gl.uniformMatrix3fv(locM, false, matBuf);");
        h.push("  gl.uniform2f(locA,aspect,1.0);")
        h.push("  var cv=petal.inv?canonInv:canonNorm;")
        h.push("  if(!cv)return;")
        h.push("  gl.bindBuffer(gl.ARRAY_BUFFER,cv.vbo);")
        h.push("  gl.vertexAttribPointer(locP,2,gl.FLOAT,false,0,0);")
        // h.push("  gl.drawArrays(gl.LINES,0,cv.count);")
        // --- NEW DRAW LOGIC ---
        // h.push("  if (typeof gCol !== 'undefined' && gCol >= 0.5 && petal.col) {")
        // h.push("      gl.uniform4f(locC, petal.col[0], petal.col[1], petal.col[2], 1.0);") // 1. Solid Color
        // h.push("      gl.drawArrays(gl.TRIANGLE_FAN, 0, cv.count);")                     // Paint surface
        // h.push("      gl.uniform4f(locC, br, br, br, 1.0);")                               // 2. White/Grey Line
        // h.push("      gl.drawArrays(gl.LINE_STRIP, 1, cv.count - 1);")                   // Paint outline on top!
        // h.push("  } else {")
        // h.push("      gl.uniform4f(locC, br, br, br, 1.0);")                               // Monochrome: Lines Only
        // h.push("      gl.drawArrays(gl.LINE_STRIP, 1, cv.count - 1);")
        // h.push("  }")
        h.push("  if (typeof gCol !== 'undefined' && gCol >= 0.5 && petal.col) {")
        h.push("      gl.uniform4f(locC, petal.col[0], petal.col[1], petal.col[2], 0.65);") // Stained glass transparency!
        h.push("      gl.drawArrays(gl.TRIANGLE_FAN, 0, cv.count);")
        h.push("      gl.uniform4f(locC, br, br, br, 1.0);")                                // Solid white line on top!
        h.push("      gl.drawArrays(gl.LINE_STRIP, 1, cv.count - 1);")
        h.push("  } else {")
        h.push("      gl.uniform4f(locC, br, br, br, 1.0);")                                // Safe Monochrome Fallback
        h.push("      gl.drawArrays(gl.LINE_STRIP, 1, cv.count - 1);")
        h.push("  }")
        h.push("}")
        h.push("function getZoomTip(){")
        h.push("  if(!ring.length) return [0,0];")
        h.push("  var lv = ring[ring.length-1];")
        h.push("  if(!lv || !lv.petals) return [0,0];")
        h.push("  var p = null;")
        h.push("  for(var i=0; i<lv.petals.length; i++){ if(lv.petals[i].isTracked){ p = lv.petals[i]; break; } }")
        // h.push("  if(!p) p = lv.petals[0];") // Safety fallback
        // h.push("  if(gMult === 1) return [p.tipx, p.tipy];")
        // h.push("  var cSz = p.sz * chainNS; var cInv = !p.inv;")
        h.push("  if(!p) p = lv.petals[0] || {sz: 1, inv: false, tipx: 0, tipy: 0, ang: 0};") // <-- Indestructible Fallback!
        h.push("  if(gMult === 1) return [p.tipx, p.tipy];")
        h.push("  var cSz = p.sz * chainNS; var cInv = !p.inv;")
        // h.push("  var spread = typeof gSpread !== 'undefined' ? gSpread : 0.8;; var cSz = p.sz * chainNS; var cInv = !p.inv;")
        h.push("  var spread = gUseDynSpread ? gDynSpreadFunc(lv.depth + 1) : (typeof gSpread !== 'undefined' ? gSpread : 0.8);")
        // h.push("  var cAng = p.ang + (lockedBranch - (gMult-1)/2)*spread;")
        h.push("  var currentM = gUseDynM ? gDynFunc(lv.depth + 1) : gMult;")
        h.push("  var cAng = p.ang + (lockedBranch - (currentM-1)/2)*spread;")
        h.push("  var cp0 = hxy(0, cSz, cInv, chainXSq);")
        h.push("  var d0 = hxy(Math.PI, cSz, cInv, chainXSq);")
        h.push("  var cx = p.tipx - (d0[0]*Math.cos(cAng) - d0[1]*Math.sin(cAng));")
        h.push("  var cy = p.tipy - (d0[0]*Math.sin(cAng) + d0[1]*Math.cos(cAng));")
        h.push("  var tx = cx + cp0[0]*Math.cos(cAng) - cp0[1]*Math.sin(cAng);")
        h.push("  var ty = cy + cp0[0]*Math.sin(cAng) + cp0[1]*Math.cos(cAng);")
        h.push("  return [tx, ty];")
        h.push("}")
        h.push("function frame(){")
        h.push("  requestAnimationFrame(frame);")
        h.push("  var tot=gB+gM+gT+0.001;")
        h.push("  sDir+=(((gT-gB)/tot)-sDir)*0.05;")
        h.push("  mom=Math.max(-MMAX,Math.min(MMAX,mom+Math.min(gRate,15)*MPUSH*sDir))*MDEC;")
        h.push("  spinA+=mom;")
        h.push("  zoomMom+=Math.min(gRate,15)*ZOOM_PUSH;")
        h.push("  zoomMom=Math.min(ZOOM_MAX,zoomMom)*ZOOM_DECAY;")
        h.push("  if(zoomMom<0)zoomMom=0;")
        h.push("  if(zoomMom<0.002){")
        h.push("    lockedSel=Math.max(0,Math.min(gN-1,Math.floor(gCh*(gN-0.001))));")
        h.push("    var remainder = (gCh*(gN-0.001)) % 1;") // Uses the leftover pitch fraction!
        h.push("    lockedBranch = Math.floor(remainder * gMult);")
        h.push("  }")
        h.push("  zProg+=zoomMom;")
        h.push("  if(zProg >= 1.0 && pendingLevel){")
        h.push("    zProg -= 1.0;")
        h.push("    zoomPath.push(lockedBranch);") // --- CHANGE 4: SAVE THE PATH ---
        h.push("    ring.push(pendingLevel);")
        h.push("    windowBase++;")
        h.push("    pendingLevel = prebuiltLevel; prebuiltLevel = null;")
        h.push("    if(windowBase >= 20){")
        h.push("      var m = typeof gMult !== 'undefined' ? gMult : 1;")
        h.push("      console.log('====== RESET TRIGGERED (m=' + m + ') ======');")
        h.push("      var _invSc = Math.pow(1/Math.max(gNS,0.05), 20);")
        h.push("      var oldCx, oldCy, newCx, newCy;")
        h.push("      if (m === 1) {")
        h.push("        var oldDummy = buildLevelData(gN, windowBase, null);")
        h.push("        var newDummy = buildLevelData(gN, 0, null);")
        h.push("        oldCx = oldDummy.petals[lockedSel].cx; oldCy = oldDummy.petals[lockedSel].cy;")
        h.push("        newCx = newDummy.petals[lockedSel].cx; newCy = newDummy.petals[lockedSel].cy;")
        h.push("        console.log('[DEBUG M=1] Math Anchors -> oldCx:', oldCx, 'newCx:', newCx);")
        h.push("      } else {")
        h.push("        var targetLv = null;")
        h.push("        for(var i=0; i<ring.length; i++){ if(ring[i].depth === windowBase) targetLv = ring[i]; }")
        h.push("        if(!targetLv) targetLv = ring[ring.length-1];")
        h.push("        var oldP = targetLv.petals[0];")
        h.push("        for(var i=0; i<targetLv.petals.length; i++){ if(targetLv.petals[i].isTracked){ oldP = targetLv.petals[i]; break; } }")
        h.push("        oldCx = oldP.cx; oldCy = oldP.cy;")
        h.push("        var newDummy = buildLevelData(gN, 0, null);")
        h.push("        var newP = newDummy.petals[0];")
        h.push("        for(var i=0; i<newDummy.petals.length; i++){ if(newDummy.petals[i].isTracked){ newP = newDummy.petals[i]; break; } }")
        h.push("        if(!newP) newP = newDummy.petals[lockedSel];")
        h.push("        newCx = newP.cx; newCy = newP.cy;")
        h.push("        console.log('[DEBUG M>1] Target Level Depth:', targetLv.depth);")
        h.push("        console.log('[DEBUG M>1] Live Anchor (oldCx):', oldCx, oldCy);")
        h.push("        console.log('[DEBUG M>1] Dest Anchor (newCx):', newCx, newCy);")
        h.push("      }")
        h.push("      var _sL = function(lv){")
        h.push("        if(!lv) return; lv.depth -= 20;")
        h.push("        for(var _pi=0; _pi<lv.petals.length; _pi++){")
        h.push("          var _p = lv.petals[_pi];")
        h.push("          _p.cx = (_p.cx - oldCx) * _invSc + newCx;")
        h.push("          _p.cy = (_p.cy - oldCy) * _invSc + newCy;")
        h.push("          _p.tipx = (_p.tipx - oldCx) * _invSc + newCx;")
        h.push("          _p.tipy = (_p.tipy - oldCy) * _invSc + newCy;")
        h.push("          _p.sz *= _invSc;")
        h.push("        }")
        h.push("      };")
        h.push("      for(var i=0; i<ring.length; i++) _sL(ring[i]);")
        h.push("      _sL(pendingLevel); _sL(prebuiltLevel);")
        h.push("      camX = (camX - oldCx) * _invSc + newCx;")
        h.push("      camY = (camY - oldCy) * _invSc + newCy;")
        h.push("      windowBase -= 20;")
        h.push("      zoomPath = zoomPath.slice(20);")
        h.push("      console.log('[DEBUG] Camera AFTER:', camX, camY);")
        h.push("    }")
        h.push("    }")
        h.push("  camZ = Math.pow(1/Math.max(gNS,0.05), windowBase + zProg);")
        h.push("  if(!pendingLevel){")
        h.push("    pendingLevel = buildLevelData(gN, windowBase + 1, ring[ring.length-1]);")
        h.push("  } else if(!prebuiltLevel){")
        h.push("    prebuiltLevel = buildLevelData(gN, pendingLevel.depth + 1, pendingLevel);")
        h.push("  }")
        h.push("  if(ring.length > gVIS + 2 && ring[0] && ring[0].petals && ring[0].petals[0]){")
        h.push("    if(camZ * ring[0].petals[0].sz * SS * 0.5 < 0.0005) {")
        h.push("      ring.shift();")
        h.push("    }")
        h.push("  }")
        h.push("  var zt=getZoomTip();")
        h.push("  camX+=(zt[0]-camX)*0.12;")
        h.push("  camY+=(zt[1]-camY)*0.12;")
        h.push("  var tilt=(gMel-0.5)*0.2;")
        h.push("  if(!ring.length||!canonNorm)return;")
        h.push("  var aspect=(canvas.height||1)/Math.max(canvas.width,1);")
        h.push("  gl.clear(gl.COLOR_BUFFER_BIT);")
        // h.push("  for(var i=0;i<ring.length;i++){")
        // h.push("    var lv=ring[i];if(!lv)continue;")
        // h.push("    var relD=lv.depth-windowBase;")
        // h.push("    var dc=depthColors[Math.min(Math.max(relD,0),depthColors.length-1)];")
        // h.push("    var br,rr,rg,rb,alpha;")
        // h.push("    if(gCol<0.5){br=Math.max(0.06,1.0-relD*0.16);rr=rg=rb=br;alpha=1.0;}")
        // h.push("    else{var hs=gTe*0.7;rr=Math.abs(dc[0]*Math.cos(hs)-dc[1]*Math.sin(hs));rg=Math.abs(dc[0]*Math.sin(hs)+dc[1]*Math.cos(hs));rb=dc[2];alpha=Math.max(0.18,1.0-relD*0.12);}")
        // h.push("    gl.uniform4f(locC,rr,rg,rb,alpha);")
        // h.push("    for(var pi=0;pi<lv.petals.length;pi++){")
        // h.push("      var p = lv.petals[pi];")
        // h.push("      drawHeart(camZ,spinA,tilt,p,camX,camY,aspect);")
        // h.push("    }")
        // h.push("  }")
        h.push("  for(var i=0;i<ring.length;i++){")
        h.push("    var lv=ring[i];if(!lv)continue;")
        h.push("    var relD=lv.depth-windowBase;")
        h.push("    var br=Math.max(0.06, 1.0 - relD * 0.16);") // Standard Monochrome fade
        h.push("    for(var pi=0;pi<lv.petals.length;pi++){")
        h.push("      var p = lv.petals[pi];")
        h.push("      drawHeart(camZ,spinA,tilt,p,camX,camY,aspect, br);") // Pass 'br' into the function
        h.push("    }")
        h.push("  }")
        h.push("}")
        h.push("window.addEventListener('resize',function(){canvas.width=window.innerWidth;canvas.height=window.innerHeight;gl.viewport(0,0,canvas.width,canvas.height);});")
        h.push("requestAnimationFrame(frame);")
        h.push("})();")
        h.push("<\/script></body></html>")
        root.html=h.join("\n")
    }
}



//------------------------------------COMMENTS TO NOT LOSE MY MIND AFTER CLEAN-UP-----------------------------------------------------------
//var limitSq = (20.0 / (typeof camZ !== 'undefined' ? camZ : 1)); This determines how far off the edge of the screen a heart can drift before the engine permanently deletes it.

//if (!p.isTracked && p.div >= 5) continue; LOD , depth patterns of neighbors (unexplored)

//if(camZ * ring[0].petals[0].sz * SS * 0.5 < 0.0005) { ring.shift(); } As cam zoom in, the oldest parent hearts get larger and eventually fly past the camera. But they are still technically in memory! This line checks if the "next biggest" shape has expanded so much that its center point is mathematically irrelevant.

//if(windowBase >= 20) Every 20 levels, the engine shifts the universe back to (0,0). We never want to make this smaller (like 10), because shifting the universe takes a tiny fraction of a millisecond. Doing it less often (every 20 or 30 levels) keeps the animation buttery smooth.


//This is where the engine transforms from a geometry viewer into a mathematical art synthesizer! By mixing and matching the formulas, you create completely different species of "flowers."The secret to a beautiful fractal is Synergy: matching the frequency (A) of your m formula with the frequency (A) of your spread formula.Here are four stunning combinations you can plug directly into your UI right now, and the science behind why they look so good.1. The "Bursting Stems" (Square Wave Synchronization)Concept: The fractal grows as a single, tight vine for two levels, and then suddenly explodes into a massive, wide 4-petal flower, before growing vines out of those petals again.Dynamic m Setup:Mode: SQRA: 2 (Switches every 2 levels)B: 1 (Grow as a single vine)C: 4 (Explode into 4 children)Dynamic Spread Setup:Mode: SQRA: 2 (Match the frequency of m!)B: 0.2 (Very tight angle so the vine zig-zags narrowly)C: 1.2 (Wide angle so the 4 children fan out beautifully without overlapping)2. The "Sea Anemone" (Phase-Shifted Sin/Cos)Concept: Sine and Cosine are mathematical twins, but one goes up while the other goes down. If you put Sine on m and Cosine on Spread, the fractal breathes organically. When it has lots of children, it clusters them tightly. When it drops to 1 child, it makes wide, dramatic leaps.Dynamic m Setup:Mode: SINA: 0.5 (A slow, smooth wave)B: 0C: 3 (Swells smoothly from 1 up to 3 children)Dynamic Spread Setup:Mode: COSA: 0.5 (Must match the 0.5 of m!)B: 0C: 1.5 (Swells from 0.0 up to 1.5 spread)3. The "Fractal Coral" (High-Frequency Chaos)Concept: By putting the frequencies (A) slightly out of sync, the fractal never quite repeats the same shape twice. It creates dense, highly overlapping organic clusters that look like coral reefs.Dynamic m Setup:Mode: MODA: 1B: 1C: 3 (Generates a steady rhythm: 1, 2, 1, 2...)Dynamic Spread Setup:Mode: SINA: 2.4 (A fast, erratic wave)B: 0C: 2.0 (Pushes the branches wildly across each other)4. The "Lotus Mandalas" (Constant M + Breathing Spread)Concept: Sometimes the most beautiful shapes happen when you leave m completely static, but make the spread dynamic. It creates perfectly nested geometric mandalas that open and close.Static m Setup:Turn Dynamic M OFF.Set Static m to 2 or 3.Dynamic Spread Setup:Mode: SINA: 0.78 (This is roughly $\pi/4$, creating a beautiful 8-step breathing cycle)B: 0C: 1.2The Golden Rule of Tuning:The A value is your "Speed" knob. If you set A to 0.1, the fractal will take 10 or 15 zoom levels to slowly morph. If you set A to 3.0, it will violently morph on every single nested layer.The C value is your "Volume" knob. Keep C for spread under 2.0 to keep it looking like a flower. If you push C to 3.0, the children will bend completely backwards into the parent!Try the "Bursting Stems" (Combo 1) first. Hit Apply, play a few notes, and watch how structurally distinct the layers become!

