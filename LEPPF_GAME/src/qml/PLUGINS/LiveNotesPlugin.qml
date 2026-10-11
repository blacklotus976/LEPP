import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Layouts 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: root
    pluginName: "Live Notation (Static BPM - Be Warned)"

    // ── Settings ────────────────────────────────────────────────────────
    property int  bpm:             120
    property string keySignature:  "C"

    // THE NEW BASE/DEPTH GRID ENGINE
    property int  gridBase:        4
    property int  gridDepth:       2
    property int  quantizeDepth:   gridBase * Math.pow(2, gridDepth)

    property bool darkMode:        true
    property bool pedalSustain:   false

    // ── Independent Hand Tracking ────────────────────────────────────────
    property var  trebleHistory: []
    property var  bassHistory: []

    property var  treblePhysicalKeys: []
    property var  trebleSliceKeys: []
    property real trebleSliceStartTime: Date.now()
    property real trebleBeatsAccumulated: 0

    property var  bassPhysicalKeys: []
    property var  bassSliceKeys: []
    property real bassSliceStartTime: Date.now()
    property real bassBeatsAccumulated: 0

    property real trebleLastReleaseTime: Date.now()
    property real bassLastReleaseTime: Date.now()
    property bool webReady: false

    // ═══════════════════════════════════════════════════════════════════
    //  SMART ENHARMONICS ENGINE
    // ═══════════════════════════════════════════════════════════════════
    function noteToVex(noteName) {
        var m = noteName.match(/^([A-Ga-g])([#b♯♭]*)([-]?\d+)$/);
        if (!m) return null;
        var letter = m[1].toLowerCase();
        var acc = m[2].replace('♯', '#').replace('♭', 'b');

        var flatKeys = ["F", "Bb", "Eb", "Ab"];
        var isFlatKey = flatKeys.indexOf(root.keySignature) !== -1;

        var noteStr = letter + acc;
        if (isFlatKey) {
            var flatMap = {"c#":"db", "d#":"eb", "f#":"gb", "g#":"ab", "a#":"bb"};
            if (flatMap[noteStr]) { letter = flatMap[noteStr][0]; acc = flatMap[noteStr][1]; }
        } else {
            var sharpMap = {"db":"c#", "eb":"d#", "gb":"f#", "ab":"g#", "bb":"a#"};
            if (sharpMap[noteStr]) { letter = sharpMap[noteStr][0]; acc = sharpMap[noteStr][1]; }
        }
        return letter + acc + "/" + m[3];
    }

    // ═══════════════════════════════════════════════════════════════════
    //  TIME SLICER ENGINE
    // ═══════════════════════════════════════════════════════════════════
    function arraysEqual(a, b) {
        if (a.length !== b.length) return false;
        var aC = a.slice().sort(); var bC = b.slice().sort();
        for (var i = 0; i < aC.length; i++) if (aC[i] !== bC[i]) return false;
        return true;
    }

    Timer {
        id: sliceTimer
        interval: {
            var msPerBeat = 60000 / root.bpm;
            var beatsPerSlice = 4.0 / root.quantizeDepth;
            var msPerSlice = msPerBeat * beatsPerSlice;
            return Math.max(5, Math.floor(msPerSlice * 0.8));
        }
        repeat: false
        onTriggered: processSlices()
    }

    function onNoteEvent(note, isPressed) {
        var s = note.trim();
        if (s === "petal1_" || s === "pedal1_") { pedalSustain = isPressed; updateWeb(); return; }

        var vexNote = noteToVex(s);
        if (!vexNote) return;

        var oct = parseInt(vexNote.split("/")[1]);
        var isTreble = (oct >= 4);

        var pKeys = isTreble ? treblePhysicalKeys.slice() : bassPhysicalKeys.slice();
        var idx = pKeys.indexOf(vexNote);

        if (isPressed && idx === -1) pKeys.push(vexNote);
        else if (!isPressed && idx > -1) pKeys.splice(idx, 1);

        if (isTreble) root.treblePhysicalKeys = pKeys;
        else root.bassPhysicalKeys = pKeys;

        sliceTimer.restart();
    }

    function processSlices() {
        var minB = 4.0 / root.quantizeDepth;
        var now = Date.now();

        // --- PROCESS TREBLE SLICE ---
        if (!arraysEqual(treblePhysicalKeys, trebleSliceKeys)) {
            var tBeats = (now - trebleSliceStartTime) / (60000 / root.bpm);
            tBeats = Math.round(tBeats / minB) * minB;

            if (tBeats >= minB) {
                if (trebleSliceKeys.length === 0) insertItem(true, { type: "rest", keys: [], beats: tBeats });
                else insertItem(true, { type: "note", keys: trebleSliceKeys.slice(), beats: tBeats });

                trebleSliceStartTime = now;
                trebleSliceKeys = treblePhysicalKeys.slice();
            } else if (trebleSliceKeys.length === 0 && treblePhysicalKeys.length > 0) {
                trebleSliceStartTime = now;
                trebleSliceKeys = treblePhysicalKeys.slice();
            }
        }

        // --- PROCESS BASS SLICE ---
        if (!arraysEqual(bassPhysicalKeys, bassSliceKeys)) {
            var bBeats = (now - bassSliceStartTime) / (60000 / root.bpm);
            bBeats = Math.round(bBeats / minB) * minB;

            if (bBeats >= minB) {
                if (bassSliceKeys.length === 0) insertItem(false, { type: "rest", keys: [], beats: bBeats });
                else insertItem(false, { type: "note", keys: bassSliceKeys.slice(), beats: bBeats });

                bassSliceStartTime = now;
                bassSliceKeys = bassPhysicalKeys.slice();
            } else if (bassSliceKeys.length === 0 && bassPhysicalKeys.length > 0) {
                bassSliceStartTime = now;
                bassSliceKeys = bassPhysicalKeys.slice();
            }
        }

        updateWeb();
    }

    function calcDurData(beats) {
        if (beats >= 3.5)  return { d: "w",  dots: false };
        if (beats >= 2.5)  return { d: "h",  dots: true  };
        if (beats >= 1.75) return { d: "h",  dots: false };
        if (beats >= 1.25) return { d: "q",  dots: true  };
        if (beats >= 0.8)  return { d: "q",  dots: false };
        if (beats >= 0.6)  return { d: "8",  dots: true  };
        if (beats >= 0.4)  return { d: "8",  dots: false };
        if (beats >= 0.3)  return { d: "16", dots: true  };
        if (beats >= 0.2)  return { d: "16", dots: false };
        if (beats >= 0.1)  return { d: "32", dots: false };
        return { d: "64", dots: false };
    }

    // ── Measure Slicer ─────────────────────────────
    function insertItem(isTreble, itemData) {
        var hist = isTreble ? trebleHistory.slice() : bassHistory.slice();
        var accum = isTreble ? trebleBeatsAccumulated : bassBeatsAccumulated;
        var minB = 4.0 / root.quantizeDepth;
        var remainingBeats = itemData.beats;

        while (remainingBeats >= minB - 0.001) {
            var spaceInMeasure = 4.0 - accum;
            var beatsToTake = Math.min(remainingBeats, spaceInMeasure);

            beatsToTake = Math.round(beatsToTake / minB) * minB;
            if (beatsToTake < minB) beatsToTake = minB;

            var durData = calcDurData(beatsToTake);

            hist.push({
                type: itemData.type,
                keys: itemData.type === "rest" ? (isTreble ? ["b/4"] : ["d/3"]) : itemData.keys,
                duration: durData.d,
                dots: durData.dots,
                beats: beatsToTake
            });

            accum += beatsToTake;
            remainingBeats -= beatsToTake;

            if (accum >= 3.99) {
                hist.push({ type: "barline" });
                accum = 0;
            }
        }

        if (isTreble) { root.trebleHistory = hist; root.trebleBeatsAccumulated = accum; }
        else { root.bassHistory = hist; root.bassBeatsAccumulated = accum; }
    }

    function updateWeb() {
        if (webReady) {
            var data = JSON.stringify({
                trebleHist: trebleHistory,
                bassHist: bassHistory,
                trebleLive: trebleSliceKeys,
                bassLive: bassSliceKeys,
                dark: darkMode,
                keySig: keySignature,
                pedal: pedalSustain
            });
            webView.runJavaScript("drawScore(" + data + ");");
        }
    }

    // ═══════════════════════════════════════════════════════════════════
    //  UI & WEB ENGINE
    // ═══════════════════════════════════════════════════════════════════
    Item {
        id: titleBar
        anchors { top:parent.top; left:parent.left; right:parent.right }
        height: 40
        RowLayout {
            anchors.fill: parent
            anchors.margins: 10
            Text { text: "♩ " + root.pluginName; color: "#7ec8e3"; font.bold: true; font.family: "monospace" }
            Item { Layout.fillWidth: true }

            Text { text: "Base:"; color: "white"; font.family: "monospace" }
            SpinBox { from: 1; to: 16; value: root.gridBase; onValueChanged: root.gridBase = value }

            Text { text: "Depth:"; color: "white"; font.family: "monospace" }
            SpinBox { from: 0; to: 6; value: root.gridDepth; onValueChanged: root.gridDepth = value }

            Text { text: "(1/" + root.quantizeDepth + ")"; color: "#7ec8e3"; font.family: "monospace"; font.bold: true }

            Text { text: "Key:"; color: "white"; font.family: "monospace" }
            ComboBox {
                model: ["C", "F", "Bb", "Eb", "Ab", "G", "D", "A", "E"]
                onCurrentTextChanged: { root.keySignature = currentText; root.updateWeb(); }
            }

            Text { text: "BPM: " + root.bpm; color: "white"; font.family: "monospace" }
            Slider { from: 60; to: 240; value: root.bpm; stepSize: 1; onMoved: root.bpm = value }
            Switch { text: "Dark"; checked: root.darkMode; onCheckedChanged: root.darkMode = checked }
            Button {
                text: "Clear";
                onClicked: {
                    root.trebleHistory = []; root.bassHistory = [];
                    root.trebleBeatsAccumulated = 0; root.bassBeatsAccumulated = 0;
                    root.trebleLastReleaseTime = Date.now();
                    root.bassLastReleaseTime = Date.now();
                    root.trebleSliceStartTime = Date.now();
                    root.bassSliceStartTime = Date.now();
                    root.treblePhysicalKeys = []; root.trebleSliceKeys = [];
                    root.bassPhysicalKeys = []; root.bassSliceKeys = [];
                    root.updateWeb();
                }
            }
        }
    }

    WebEngineView {
        id: webView
        anchors { top: titleBar.bottom; bottom: parent.bottom; left: parent.left; right: parent.right }
        backgroundColor: root.darkMode ? "#090910" : "#f6f1e9"

        onLoadingChanged: (req) => {
            if(req.status === WebEngineView.LoadSucceededStatus) {
                root.webReady = true;
                root.updateWeb();
            }
        }

        Component.onCompleted: {
            var h = [];
            h.push("<!DOCTYPE html><html><head><style>body { margin: 0; overflow-x: auto; overflow-y: hidden; }</style>");
            h.push("<script src='https://cdn.jsdelivr.net/npm/vexflow@4.2.2/build/cjs/vexflow.js'></script>");
            h.push("</head><body><div id='output'></div><script>");
            h.push("const VF = Vex.Flow;");

            h.push("function drawScore(data) {");
            h.push("  const div = document.getElementById('output');");
            h.push("  div.innerHTML = '';");
            h.push("  if (data.trebleHist.length === 0 && data.bassHist.length === 0 && data.trebleLive.length === 0 && data.bassLive.length === 0) return;");

            h.push("  let maxLength = Math.max(data.trebleHist.length, data.bassHist.length) + 2;");
            h.push("  const renderer = new VF.Renderer(div, VF.Renderer.Backends.SVG);");
            h.push("  renderer.resize(maxLength * 100 + 150, 400);");
            h.push("  const context = renderer.getContext();");
            h.push("  context.setFillStyle(data.dark ? '#e8d88a' : '#111');");
            h.push("  context.setStrokeStyle(data.dark ? '#e8d88a' : '#111');");

            h.push("  const staveTreble = new VF.Stave(10, 40, maxLength * 100 + 100);");
            h.push("  const staveBass = new VF.Stave(10, 160, maxLength * 100 + 100);");
            h.push("  staveTreble.addClef('treble').addKeySignature(data.keySig).setContext(context).draw();");
            h.push("  staveBass.addClef('bass').addKeySignature(data.keySig).setContext(context).draw();");
            h.push("  const connector = new VF.StaveConnector(staveTreble, staveBass);");
            h.push("  connector.setType(VF.StaveConnector.type.BRACE).setContext(context).draw();");
            h.push("  connector.setType(VF.StaveConnector.type.SINGLE_LEFT).setContext(context).draw();");

            h.push("  let trebleNotes = []; let bassNotes = [];");
            h.push("  let totalBeatsT = 0; let totalBeatsB = 0;");
            h.push("  let tiesToDraw = [];");

            // JAVASCRIPT AUTO-TIE ENGINE
            h.push("  function processVoices(history, noteArray, isTreble) {");
            h.push("      let prevNoteObj = null; let prevKeys = []; let totalB = 0;");
            h.push("      history.forEach(ev => {");
            h.push("          if (ev.type === 'barline') { noteArray.push(new VF.BarNote()); return; }");
            h.push("          totalB += ev.beats;");
            h.push("          let dur = ev.type === 'rest' ? ev.duration + 'r' : ev.duration;");

            // AUTO-STEMMING FIX APPLIED HERE
            h.push("          let note = new VF.StaveNote({ clef: isTreble ? 'treble' : 'bass', keys: ev.keys, duration: dur, auto_stem: true });");

            h.push("          if (ev.dots) VF.Dot.buildAndAttach([note], { all: true });");
            h.push("          if (ev.type !== 'rest') {");
            h.push("              ev.keys.forEach((k, i) => { let a = k.match(/([b#]+)/); if(a) note.addModifier(new VF.Accidental(a[0]), i); });");
            h.push("              if (prevNoteObj) {");
            h.push("                  let fIdx = []; let lIdx = [];");
            h.push("                  ev.keys.forEach((k, i) => { let pI = prevKeys.indexOf(k); if(pI > -1) { fIdx.push(pI); lIdx.push(i); } });");
            h.push("                  if (fIdx.length > 0) tiesToDraw.push(new VF.StaveTie({ first_note: prevNoteObj, last_note: note, first_indices: fIdx, last_indices: lIdx }));");
            h.push("              }");
            h.push("              prevNoteObj = note; prevKeys = ev.keys;");
            h.push("          } else { prevNoteObj = null; prevKeys = []; }");
            h.push("          noteArray.push(note);");
            h.push("      });");
            h.push("      return totalB;");
            h.push("  }");

            h.push("  totalBeatsT = processVoices(data.trebleHist, trebleNotes, true);");
            h.push("  totalBeatsB = processVoices(data.bassHist, bassNotes, false);");

            // LIVE DRAWING (Also applied auto_stem: true)
            h.push("  if (data.trebleLive.length > 0) {");
            h.push("      let tLive = new VF.StaveNote({ clef: 'treble', keys: data.trebleLive, duration: 'q', auto_stem: true });");
            h.push("      data.trebleLive.forEach((k, i) => { let a = k.match(/([b#]+)/); if(a) tLive.addModifier(new VF.Accidental(a[0]), i); });");
            h.push("      tLive.setStyle({fillStyle: '#33ffbb', strokeStyle: '#33ffbb'}); trebleNotes.push(tLive); totalBeatsT += 1;");
            h.push("  }");
            h.push("  if (data.bassLive.length > 0) {");
            h.push("      let bLive = new VF.StaveNote({ clef: 'bass', keys: data.bassLive, duration: 'q', auto_stem: true });");
            h.push("      data.bassLive.forEach((k, i) => { let a = k.match(/([b#]+)/); if(a) bLive.addModifier(new VF.Accidental(a[0]), i); });");
            h.push("      bLive.setStyle({fillStyle: '#33ffbb', strokeStyle: '#33ffbb'});");
            h.push("      if (data.pedal) bLive.addModifier(new VF.Annotation('Ped.').setVerticalJustification(VF.Annotation.VerticalJustify.BOTTOM), 0);");
            h.push("      bassNotes.push(bLive); totalBeatsB += 1;");
            h.push("  }");

            // TICK SYNCHRONIZATION
            h.push("  let maxBeats = Math.ceil(Math.max(totalBeatsT, totalBeatsB, 4));");
            h.push("  function fillGhostBeats(voiceArr, diff) {");
            h.push("      while (diff >= 0.49) {");
            h.push("          let dur = '8'; let b = 0.5;");
            h.push("          if (diff >= 3.9) { dur = 'w'; b = 4; }");
            h.push("          else if (diff >= 1.9) { dur = 'h'; b = 2; }");
            h.push("          else if (diff >= 0.9) { dur = 'q'; b = 1; }");
            h.push("          voiceArr.push(new VF.GhostNote({ duration: dur })); diff -= b;");
            h.push("      }");
            h.push("  }");
            h.push("  fillGhostBeats(trebleNotes, maxBeats - totalBeatsT);");
            h.push("  fillGhostBeats(bassNotes, maxBeats - totalBeatsB);");

            // FORMAT & DRAW
            h.push("  let trebleVoice = new VF.Voice({num_beats: maxBeats, beat_value: 4}).setStrict(false).addTickables(trebleNotes);");
            h.push("  let bassVoice = new VF.Voice({num_beats: maxBeats, beat_value: 4}).setStrict(false).addTickables(bassNotes);");
            h.push("  new VF.Formatter().joinVoices([trebleVoice, bassVoice]).format([trebleVoice, bassVoice], Math.max(maxLength * 100, 400));");

            h.push("  trebleVoice.draw(context, staveTreble);");
            h.push("  bassVoice.draw(context, staveBass);");
            h.push("  tiesToDraw.forEach(t => t.setContext(context).draw());");

            h.push("  window.scrollTo(document.body.scrollWidth, 0);");
            h.push("}");
            h.push("</script></body></html>");
            webView.loadHtml(h.join("\n"));
        }
    }
}