import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15
import QtQuick.Window 2.15
import QtMultimedia
import Qt.labs.platform 1.1 as Labs

/* =========================================================================
   TRAINING LOG VIEWER — pure QML/JS, no external deps
   Visualises train/val loss + activation / hybrid-core / fc_hist / fc_out
   distributions from RKWixer CSV logs. Records frames to PNG with an
   auto-written ffmpeg stitch script so you get a perfect-FPS MP4 with one
   double-click.
   ========================================================================= */
ApplicationWindow {
  id: window
  visible: true
  width:  1440
  height: 900
  minimumWidth:  1100
  minimumHeight: 720
  title: "Loom — Training Log Studio"
  color: "#070a14"

  // ---------- THEME ----------
  readonly property color bgDeep:   "#070a14"
  readonly property color bgPanel:  "#0f1626"
  readonly property color bgRaised: "#172037"
  readonly property color line:     "#1f2940"
  readonly property color ink:      "#e7eef9"
  readonly property color muted:    "#7f8aa3"
  readonly property color accent:   "#22d3ee"     // cyan
  readonly property color accent2:  "#f472b6"     // magenta
  readonly property color train:    "#34d399"     // emerald
  readonly property color val:      "#fb7185"     // rose

  // 16-stop categorical palette (distinguishable + aesthetic)
  readonly property var palette: [
    "#22d3ee","#f472b6","#fbbf24","#34d399","#a78bfa","#fb7185",
    "#38bdf8","#84cc16","#f97316","#14b8a6","#6366f1","#eab308",
    "#e879f9","#10b981","#f43f5e","#0ea5e9"
  ]

  // ---------- DATA STATE ----------
  property var    csvData: null
  property string csvBaseName: ""
  property string csvDir: ""
  property int    totalEpochs: 0
  property int    currentEpoch: 0
  property real   progress: 0       // [0..1] interp between currentEpoch-1 and currentEpoch
  property bool   playing: false
  property bool   recording: false
  property int    fps: 30
  property int    framesPerEpoch: 6        // ~200ms per epoch at 30fps → 50 epochs ≈ 10s video
  property string nativeMp4Path: ""

  // Every Canvas in the chart Component listens to this signal and calls requestPaint.
  // Lets one Component be instantiated in two windows without name conflicts.
  signal repaintRequested()

  // Detected columns
  property var trainLoss: []
  property var valLoss: []
  property real lossMin: 0
  property real lossMax: 1
  property string lossScale: "linear"   // or "log"

  // Distribution panels (auto-detected). Each: {title, kind, columns, colors}
  // kind ∈ "pie" | "bars"
  property var panels: []

  // ---------- LOG ----------
  property string debugText: ""
  function log(msg){
    debugText = (new Date().toLocaleTimeString() + "  " + msg + "\n") + debugText
    if (debugText.length > 6000) debugText = debugText.substring(0, 6000)
    console.log(msg)
  }

  // =====================================================================
  // CSV LOADING
  // =====================================================================
  function urlToPath(u){
    var s = String(u)
    if (s.indexOf("file:///") === 0) s = s.substring(8)
    else if (s.indexOf("file://") === 0) s = s.substring(7)
    return decodeURIComponent(s)
  }
  function dirOf(path){
    var i = Math.max(path.lastIndexOf("/"), path.lastIndexOf("\\"))
    return i >= 0 ? path.substring(0, i) : ""
  }
  function baseNameOf(path){
    var i = Math.max(path.lastIndexOf("/"), path.lastIndexOf("\\"))
    var f = i >= 0 ? path.substring(i+1) : path
    return f.replace(/\.csv$/i, "")
  }

  function loadCSV(fileUrl){
    log("Loading " + fileUrl)
    var xhr = new XMLHttpRequest()
    xhr.open("GET", fileUrl, true)
    xhr.onreadystatechange = function(){
      if (xhr.readyState === XMLHttpRequest.DONE){
        if (xhr.status === 0 || xhr.status === 200){
          var localPath = urlToPath(fileUrl)
          csvBaseName = baseNameOf(localPath)
          csvDir      = dirOf(localPath)
          parseCSV(xhr.responseText)
        } else log("HTTP " + xhr.status)
      }
    }
    xhr.onerror = function(){ log("XHR error") }
    xhr.send()
  }

  function parseCSV(text){
    var lines = text.split(/\r?\n/).filter(function(l){ return l.trim().length > 0 })
    if (lines.length < 2){ log("CSV too short"); return }
    var headers = lines[0].split(",").map(function(h){ return h.trim() })
    var data = []
    for (var i=1;i<lines.length;i++){
      var v = lines[i].split(",")
      if (v.length !== headers.length) continue
      var row = {}
      for (var j=0;j<headers.length;j++) row[headers[j]] = parseFloat(v[j])
      data.push(row)
    }
    if (!data.length){ log("CSV empty"); return }
    csvData = data
    totalEpochs = data.length
    log("Parsed " + data.length + " rows, " + headers.length + " cols")

    // -- find train/val loss columns
    var trainCol = null, valCol = null
    for (var k=0;k<headers.length;k++){
      var lo = headers[k].toLowerCase()
      if (!trainCol && lo.indexOf("train_loss") !== -1) trainCol = headers[k]
      if (!valCol   && lo.indexOf("val_loss")   !== -1) valCol   = headers[k]
    }
    if (!trainCol || !valCol){ log("Missing train_loss/val_loss"); return }

    var tl = data.map(function(r){ return r[trainCol] })
    var vl = data.map(function(r){ return r[valCol] })
    trainLoss = tl
    valLoss   = vl

    // Y range w/ padding. If extreme dynamic range, switch to log scale.
    var all = tl.concat(vl).filter(function(x){ return isFinite(x) && x > 0 })
    var lo2 = Math.min.apply(null, all)
    var hi2 = Math.max.apply(null, all)
    if (hi2 / Math.max(lo2, 1e-9) > 80){
      lossScale = "log"
      lossMin   = Math.max(lo2 * 0.5, 1e-6)
      lossMax   = hi2 * 1.5
    } else {
      lossScale = "linear"
      var pad = (hi2 - lo2) * 0.08
      if (pad === 0) pad = Math.max(1, hi2*0.1)
      lossMin = lo2 - pad
      lossMax = hi2 + pad
    }

    // -- detect distribution panels --
    panels = detectPanels(headers)

    // -- ready --
    currentEpoch = 0
    progress = 1.0
    schedulePaint()
    statusText.text = csvBaseName + " · " + totalEpochs + " epochs · " + panels.length + " distribution panel(s) · " + lossScale + " loss axis"
    recMp4Btn.enabled = true
    progressSlider.enabled = true
    progressSlider.from = 0
    progressSlider.to   = totalEpochs - 1
    progressSlider.value = 0
  }

  // Group columns by common prefix from a stop list. Returns array of panels.
  function detectPanels(headers){
    var result = []

    // 1. HYBRID CORE GATES — "*_gate_*"
    var gateCols = headers.filter(function(h){ return /(^|\.)conditional_mixer.*_gate_/.test(h) || /_gate_[^.]+$/.test(h) })
    if (gateCols.length > 0){
      result.push({
        title:   "Hybrid core gates",
        subtitle:"learnable mixture over expert cores",
        kind:    "bars",
        columns: gateCols,
        names:   gateCols.map(function(c){ return c.split("_gate_").pop() }),
        colors:  gateCols.map(function(_, i){ return palette[i % palette.length] })
      })
    }

    // 2. TOP-LEVEL ACTIVATIONS — feature_mixing_hist.activation_X or generic activation_X
    var actCols = headers.filter(function(h){
      return /(^|\.)feature_mixing(_hist|_out)?\.activation_/.test(h) ||
             (/(^|\.)activation_[a-z]+$/.test(h) && !/_gate_/.test(h) && !/\.experts\./.test(h))
    })
    if (actCols.length > 0){
      result.push({
        title:   "Activation mixture (top-level)",
        subtitle:"learnable Σ over activation functions",
        kind:    "pie",
        columns: actCols,
        names:   actCols.map(function(c){ return c.split(".activation_").pop().split("_").pop() }),
        colors:  actCols.map(function(_, i){ return palette[(i+2) % palette.length] })
      })
    }

    // 3. fc_hist HyperCore experts — "fc_hist_*"
    var fchCols = headers.filter(function(h){ return /(^|\.)fc_hist_[^.]+$/.test(h) && h !== "fc_hist" })
    if (fchCols.length > 0){
      result.push({
        title:   "fc_hist · HyperCore experts",
        subtitle:"UniversalLinear weighted-sum of parameterisations",
        kind:    "bars",
        columns: fchCols,
        names:   fchCols.map(function(c){ return c.replace(/^.*fc_hist_/, "") }),
        colors:  fchCols.map(function(_, i){ return palette[(i+5) % palette.length] })
      })
    }

    // 4. fc_out HyperCore experts
    var fcoCols = headers.filter(function(h){ return /(^|\.)fc_out_[^.]+$/.test(h) && h !== "fc_out" })
    if (fcoCols.length > 0){
      result.push({
        title:   "fc_out · HyperCore experts",
        subtitle:"UniversalLinear weighted-sum of parameterisations",
        kind:    "bars",
        columns: fcoCols,
        names:   fcoCols.map(function(c){ return c.replace(/^.*fc_out_/, "") }),
        colors:  fcoCols.map(function(_, i){ return palette[(i+8) % palette.length] })
      })
    }

    // 5. PER-EXPERT NESTED ACTIVATIONS — only if no top-level distros, to avoid clutter
    if (result.length <= 1){
      var nestedActCols = headers.filter(function(h){ return /\.experts\..*\.activation_/.test(h) })
      // group by expert name
      var groups = {}
      nestedActCols.forEach(function(h){
        var m = h.match(/\.experts\.([^.]+)\./)
        if (!m) return
        var expert = m[1]
        if (!groups[expert]) groups[expert] = []
        groups[expert].push(h)
      })
      Object.keys(groups).slice(0,2).forEach(function(expert, idx){
        var cols = groups[expert]
        result.push({
          title:   expert + " · expert activations",
          subtitle:"nested activation mixture inside this expert core",
          kind:    "pie",
          columns: cols,
          names:   cols.map(function(c){ return c.split(".activation_").pop() }),
          colors:  cols.map(function(_, i){ return palette[(i+idx*3) % palette.length] })
        })
      })
    }

    return result
  }

  // =====================================================================
  // VALUE LOOKUPS / NORMALISATION
  // =====================================================================
  function epochRow(idx){
    idx = Math.max(0, Math.min(totalEpochs-1, idx))
    return csvData[idx]
  }
  function normalisedShares(epochIdx, columns){
    var row = epochRow(epochIdx)
    var raw = columns.map(function(c){ var x = row[c]; return isFinite(x) && x > 0 ? x : 0 })
    var sum = raw.reduce(function(a,b){ return a+b }, 0)
    if (sum <= 0) return raw.map(function(){ return 0 })
    return raw.map(function(x){ return x / sum })
  }
  function lerpArrays(a, b, t){
    var out = new Array(a.length)
    for (var i=0;i<a.length;i++) out[i] = a[i] * (1-t) + b[i] * t
    return out
  }
  function liveShares(panel){
    if (totalEpochs === 0) return panel.columns.map(function(){ return 0 })
    var ePrev = Math.max(0, currentEpoch - 1)
    var prev  = normalisedShares(ePrev,         panel.columns)
    var curr  = normalisedShares(currentEpoch,  panel.columns)
    return lerpArrays(prev, curr, progress)
  }
  function liveLoss(idx, arr){
    if (totalEpochs === 0) return 0
    var ePrev = Math.max(0, currentEpoch - 1)
    return arr[ePrev] * (1-progress) + arr[currentEpoch] * progress
  }

  // =====================================================================
  // PLAYBACK + RECORDING ENGINE
  // =====================================================================
  Timer {
    id: playTimer
    interval: Math.round(1000 / fps)
    repeat: true
    onTriggered: stepRealtime()
  }
  function stepRealtime(){
    // 1 epoch per (framesPerEpoch) ticks. Each tick advances progress by 1/N.
    progress += 1 / framesPerEpoch
    if (progress >= 1.0){
      progress = 0
      if (currentEpoch + 1 < totalEpochs){
        currentEpoch++
        progressSlider.value = currentEpoch
      } else {
        stopPlay()
        progress = 1.0
      }
    }
    schedulePaint()
  }
  function startPlay(){
    if (playing) return
    if (currentEpoch >= totalEpochs - 1){ currentEpoch = 0; progress = 0 }
    playing = true
    playBtn.text = "Pause"
    if (recording) startNativeRecording()
    else playTimer.start()
  }
  function stopPlay(){
    playing = false
    playBtn.text = "Play"
    playTimer.stop()
    if (recording) finishNativeRecording()
  }

  // ----- native MP4 record (ScreenCapture + MediaRecorder, FFmpeg backend) -----
  function startNativeRecording(){
    if (!nativeMp4Path){
      mp4SaveDialog.open()
      return
    }
    // 1. show recording window as TRUE FULLSCREEN — covers taskbar too.
    //    Frameless + always-on-top keeps it the only thing on screen.
    recordWin.showFullScreen()
    recordWin.raise()
    recordWin.requestActivate()
    // 2. give the OS a moment to bring it to front, then start capture
    captureStarter.start()
  }
  Timer {
    id: captureStarter
    interval: 350
    repeat: false
    onTriggered: {
      nativeRecorder.outputLocation = "file:///" + nativeMp4Path.replace(/\\/g, "/").replace(/^\/+/, "")
      nativeRecorder.videoFrameRate = fps
      currentEpoch = 0
      progress = 0
      schedulePaint()
      log("Activating screen capture…")
      nativeScreen.active = true
      Qt.callLater(function(){ nativeRecorder.record() })
    }
  }
  function finishNativeRecording(){
    if (nativeRecorder.recorderState === MediaRecorder.RecordingState){
      nativeRecorder.stop()
    }
    nativeScreen.active = false
    closeRecordWindow()
  }
  function closeRecordWindow(){
    // Hide ONLY the record window cleanly, then re-focus the studio.
    // Using visible=false (not close()) so we don't re-trigger onClosing→stopPlay loop.
    if (!recordWin.visible) return
    recordWin.visible = false
    Qt.callLater(function(){
      window.raise()
      window.requestActivate()
    })
  }

  // Trigger canvas repaints
  function schedulePaint(){ repaintRequested() }

  // =====================================================================
  // UI
  // =====================================================================
  header: Rectangle {
    color: bgPanel
    implicitHeight: 56
    Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: line }
    RowLayout {
      anchors.fill: parent
      anchors.margins: 12
      spacing: 14

      // Logo / title
      Item {
        Layout.preferredWidth: 180
        Layout.fillHeight: true
        RowLayout {
          anchors.fill: parent
          spacing: 8
          Rectangle {
            width: 12; height: 12; radius: 2
            color: accent
            Layout.alignment: Qt.AlignVCenter
          }
          Text {
            text: "LOOM · LOG STUDIO"
            color: ink
            font.family: "Segoe UI"; font.pointSize: 11; font.bold: true
            font.letterSpacing: 1.5
            Layout.alignment: Qt.AlignVCenter
          }
        }
      }

      ToolButton {
        text: "Load CSV"
        onClicked: fileDialog.open()
        contentItem: Text {
          text: parent.text
          color: ink
          font.family: "Segoe UI"; font.pointSize: 10; font.bold: true
        }
        background: Rectangle {
          radius: 4; color: parent.hovered ? bgRaised : "transparent"
          border.color: line; border.width: 1
        }
      }
      ToolButton {
        id: playBtn
        text: recording ? "Recording…" : (playing ? "Pause" : "Play")
        enabled: !recording && csvData !== null
        onClicked: if (!recording) (playing ? stopPlay() : startPlay())
        contentItem: Text {
          text: parent.text
          color: parent.enabled ? (playing ? accent2 : accent) : muted
          font.family: "Segoe UI"; font.pointSize: 10; font.bold: true
        }
        background: Rectangle {
          radius: 4; color: parent.hovered && parent.enabled ? bgRaised : "transparent"
          border.color: parent.enabled ? (playing ? accent2 : accent) : line; border.width: 1
        }
      }
      // NATIVE MP4 REC: ScreenCapture → MediaRecorder via spawned fullscreen recordWin
      ToolButton {
        id: recMp4Btn
        text: "●  RECORD MP4  ▶"
        enabled: false
        checkable: true
        Layout.preferredHeight: 36
        onCheckedChanged: {
          if (checked){
            recording = true
            if (!nativeMp4Path) mp4SaveDialog.open()
          } else {
            recording = false
            if (nativeRecorder.recorderState === MediaRecorder.RecordingState) finishNativeRecording()
          }
        }
        ToolTip.text: "Real-time screen capture → real .mp4 file (h.264). One file, no ffmpeg. Captures whole screen — position window first, don't move others."
        ToolTip.visible: hovered
        ToolTip.delay: 400
        contentItem: Text {
          text: parent.text
          color: parent.checked ? "#070a14" : (parent.enabled ? "#070a14" : muted)
          font.family: "Segoe UI"; font.pointSize: 10; font.bold: true
        }
        background: Rectangle {
          radius: 5
          color: parent.checked ? "#fb7185" :
                 (parent.enabled ? (parent.hovered ? "#5eead4" : accent) : "#1a2236")
          border.color: parent.checked ? "#fb7185" : accent; border.width: 1
        }
      }


      Item { width: 8 }

      Text {
        text: "fps"
        color: muted
        font.family: "Consolas"; font.pointSize: 9
      }
      SpinBox {
        from: 12; to: 60; value: fps; editable: true
        onValueChanged: fps = value
        Layout.preferredWidth: 80
      }
      Text {
        text: "f/epoch"
        color: muted
        font.family: "Consolas"; font.pointSize: 9
      }
      SpinBox {
        from: 1; to: 12; value: framesPerEpoch; editable: true
        onValueChanged: framesPerEpoch = value
        Layout.preferredWidth: 80
      }

      Item { Layout.fillWidth: true }

      Text {
        id: statusText
        text: "Load a training-log CSV to begin."
        color: muted
        font.family: "Segoe UI"; font.pointSize: 10
      }
    }
  }

  Labs.FileDialog {
    id: fileDialog
    title: "Open training log CSV"
    nameFilters: ["CSV files (*.csv)"]
    onAccepted: loadCSV(file)
  }
  Labs.FileDialog {
    id: mp4SaveDialog
    title: "Save MP4 as…"
    fileMode: Labs.FileDialog.SaveFile
    nameFilters: ["MP4 video (*.mp4)"]
    defaultSuffix: "mp4"
    onAccepted: {
      nativeMp4Path = urlToPath(file)
      log("MP4 will be saved to: " + nativeMp4Path)
      startNativeRecording()
    }
    onRejected: {
      recording = false
      recMp4Btn.checked = false
    }
  }

  // -------- NATIVE SCREEN-CAPTURE → MP4 (works with FFmpeg backend) --------
  // FFmpeg backend on Windows doesn't support WindowCapture enumeration —
  // ScreenCapture is universal. The recording window goes maximized + frameless
  // during recording so it covers the screen → captured video contains only the chart.
  CaptureSession {
    id: nativeSession
    screenCapture: ScreenCapture {
      id: nativeScreen
      active: false
      onErrorChanged: if (error !== ScreenCapture.NoError) log("ScreenCapture error: " + errorString)
    }
    recorder: MediaRecorder {
      id: nativeRecorder
      mediaFormat {
        fileFormat: MediaFormat.MPEG4
        videoCodec: MediaFormat.VideoCodec.H264
      }
      quality: MediaRecorder.VeryHighQuality
      videoFrameRate: fps
      onRecorderStateChanged: {
        if (recorderState === MediaRecorder.RecordingState){
          log("MP4 recording → " + actualLocation)
          // brief grace period so first frames aren't blank, then auto-play from epoch 0
          playStarter.start()
        } else if (recorderState === MediaRecorder.StoppedState){
          var saved = urlToPath(actualLocation)
          log("MP4 saved → " + saved)
          recording = false
          recMp4Btn.checked = false
          nativeScreen.active = false
          closeRecordWindow()                   // close ONLY recordWin + raise studio
          mp4DoneDialog.savedPath = saved
          mp4DoneDialog.open()
          nativeMp4Path = ""
        }
      }
      onErrorOccurred: function(error, errorString){
        log("MediaRecorder error: " + errorString)
        recording = false
        recMp4Btn.checked = false
      }
    }
  }
  Timer {
    id: playStarter
    interval: 350
    repeat: false
    onTriggered: {
      // recording is live — auto-play from start. Ignore the Play button state.
      playing = true
      playBtn.text = "Recording…"
      currentEpoch = 0
      progress = 0
      schedulePaint()
      playTimer.start()
    }
  }

  // -------- Native MP4 finished dialog --------
  Dialog {
    id: mp4DoneDialog
    property string savedPath: ""
    title: "MP4 recording complete"
    standardButtons: Dialog.Close
    modal: true
    anchors.centerIn: parent
    width: 640
    background: Rectangle { color: bgPanel; border.color: line; border.width: 1; radius: 8 }
    header: Rectangle {
      color: "transparent"; height: 44
      Text {
        anchors.left: parent.left; anchors.leftMargin: 18
        anchors.verticalCenter: parent.verticalCenter
        text: mp4DoneDialog.title
        color: ink; font.family: "Segoe UI"; font.pointSize: 13; font.bold: true
      }
    }
    contentItem: Column {
      spacing: 14; padding: 18
      Rectangle {
        width: 604; height: 60
        color: bgRaised; radius: 6; border.color: accent; border.width: 1
        Column {
          anchors.fill: parent; anchors.margins: 12
          Text { text: "OUTPUT FILE"; color: muted; font.family: "Segoe UI"; font.pointSize: 8; font.bold: true; font.letterSpacing: 1.5 }
          Text { text: mp4DoneDialog.savedPath; color: accent; font.family: "Consolas"; font.pointSize: 11; font.bold: true; wrapMode: Text.WrapAnywhere; width: 580 }
        }
      }
      Text {
        width: 604
        wrapMode: Text.Wrap
        text: "Native h.264 MP4 via QtMultimedia window capture (Qt 6.6+). Real-time recording — visual quality depends on system load during playback."
        color: muted
        font.family: "Segoe UI"; font.pointSize: 10
      }
      Row {
        spacing: 10
        Button {
          text: "Open file location"
          onClicked: {
            var folder = mp4DoneDialog.savedPath.replace(/[\\\/][^\\\/]+$/, "")
            Qt.openUrlExternally("file:///" + folder.replace(/\\/g, "/").replace(/^\/+/, ""))
          }
          contentItem: Text { text: parent.text; color: ink; font.family: "Segoe UI"; font.pointSize: 10; font.bold: true }
          background: Rectangle { radius: 4; color: parent.hovered ? bgRaised : "#0c1224"; border.color: accent; border.width: 1 }
        }
        Button {
          text: "Play in default app"
          onClicked: Qt.openUrlExternally("file:///" + mp4DoneDialog.savedPath.replace(/\\/g, "/").replace(/^\/+/, ""))
          contentItem: Text { text: parent.text; color: ink; font.family: "Segoe UI"; font.pointSize: 10; font.bold: true }
          background: Rectangle { radius: 4; color: parent.hovered ? bgRaised : "#0c1224"; border.color: line; border.width: 1 }
        }
      }
    }
  }

  // =====================================================================
  // MAIN SCENE — toolbar (header) + chart Loader + scrubber + debug log.
  // Play/Pause works here normally. When RECORD is clicked, a SECOND window
  // (recordWin) opens with another instance of the same chart Component and
  // gets captured — the main window stays available to you.
  // =====================================================================

  // The chart UI as a reusable Component. Used by the main window's Loader
  // AND by the recording window's Loader. Both instances repaint when the
  // root's repaintRequested signal fires.
  Component {
    id: chartComponent
    Rectangle {
      color: bgDeep

      Rectangle {
        anchors.fill: parent
        gradient: Gradient {
          GradientStop { position: 0.0; color: "#0c1224" }
          GradientStop { position: 1.0; color: "#06090f" }
        }
      }
      Canvas {
        anchors.fill: parent
        opacity: 0.35
        onPaint: {
          var c = getContext("2d")
          c.clearRect(0, 0, width, height)
          c.fillStyle = "#1f2940"
          for (var y=0; y<height; y+=18){
            for (var x=(y/18)%2 === 0 ? 0 : 9; x<width; x+=18){ c.fillRect(x, y, 1, 1) }
          }
        }
        Component.onCompleted: requestPaint()
      }
      Rectangle {
        anchors.fill: parent
        gradient: Gradient {
          GradientStop { position: 0.0; color: "#00000000" }
          GradientStop { position: 1.0; color: "#0000005a" }
        }
      }
      Rectangle {
        x: -200; y: -200; width: 600; height: 600; radius: 300; opacity: 0.18
        gradient: Gradient {
          GradientStop { position: 0.0; color: accent }
          GradientStop { position: 1.0; color: "#22d3ee00" }
        }
      }
      Rectangle {
        x: parent.width - 400; y: parent.height - 400; width: 600; height: 600; radius: 300; opacity: 0.12
        gradient: Gradient {
          GradientStop { position: 0.0; color: accent2 }
          GradientStop { position: 1.0; color: "#f472b600" }
        }
      }

      ColumnLayout {
        anchors.fill: parent
        anchors.margins: 22
        spacing: 16

        Canvas {
          id: hdrCanvas
          Layout.fillWidth: true
          Layout.preferredHeight: 72
          Connections { target: window; function onRepaintRequested(){ hdrCanvas.requestPaint() } }
          onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            ctx.fillStyle = ink
            ctx.font = "600 28px 'Segoe UI'"
            ctx.textBaseline = "top"
            ctx.fillText(csvBaseName || "—", 0, 4)
            ctx.fillStyle = muted
            ctx.font = "12px 'Segoe UI'"
            ctx.fillText("training log · " + totalEpochs + " epochs · " + panels.length + " distribution panel" + (panels.length===1?"":"s") + " · " + lossScale + " loss axis", 0, 38)
            ctx.textAlign = "right"
            var rx = width, colW = 180
            var col1 = rx - colW*2 - 24, col2 = rx - colW - 12, col3 = rx
            ctx.fillStyle = accent; ctx.font = "700 11px 'Consolas'"
            ctx.fillText("EPOCH", col1, 6)
            ctx.fillStyle = ink; ctx.font = "300 26px 'Consolas'"
            ctx.fillText(currentEpoch + " / " + Math.max(0, totalEpochs-1), col1, 24)
            ctx.fillStyle = train; ctx.font = "700 11px 'Consolas'"
            ctx.fillText("TRAIN LOSS", col2, 6)
            ctx.fillStyle = ink; ctx.font = "300 26px 'Consolas'"
            ctx.fillText(formatLoss(liveLoss(currentEpoch, trainLoss)), col2, 24)
            ctx.fillStyle = val; ctx.font = "700 11px 'Consolas'"
            ctx.fillText("VAL LOSS", col3, 6)
            ctx.fillStyle = ink; ctx.font = "300 26px 'Consolas'"
            ctx.fillText(formatLoss(liveLoss(currentEpoch, valLoss)), col3, 24)
            ctx.strokeStyle = line; ctx.lineWidth = 1
            ctx.beginPath(); ctx.moveTo(0, height - 0.5); ctx.lineTo(width, height - 0.5); ctx.stroke()
          }
        }

        Rectangle {
          Layout.fillWidth: true
          Layout.preferredHeight: panels.length > 0 ? 280 : 480
          color: bgPanel; radius: 12
          border.color: line; border.width: 1
          Text {
            text: "TRAINING & VALIDATION LOSS"
            color: muted
            font.family: "Segoe UI"; font.pointSize: 9; font.bold: true; font.letterSpacing: 1.5
            anchors.top: parent.top; anchors.left: parent.left; anchors.margins: 14
          }
          Canvas {
            id: lossCanvasC
            anchors.fill: parent; anchors.topMargin: 36; anchors.margins: 14
            antialiasing: true
            Connections { target: window; function onRepaintRequested(){ lossCanvasC.requestPaint() } }
            onPaint: drawLoss(getContext("2d"), width, height)
          }
        }

        GridLayout {
          Layout.fillWidth: true; Layout.fillHeight: true
          visible: panels.length > 0
          columns: panels.length >= 3 ? 3 : panels.length
          columnSpacing: 14; rowSpacing: 14
          Repeater {
            model: panels
            delegate: Rectangle {
              Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: 240
              color: bgPanel; radius: 12
              border.color: line; border.width: 1
              property var panel: modelData
              ColumnLayout {
                anchors.fill: parent; anchors.margins: 14; spacing: 4
                Text {
                  text: panel.title.toUpperCase()
                  color: muted
                  font.family: "Segoe UI"; font.pointSize: 9; font.bold: true; font.letterSpacing: 1.5
                }
                Text {
                  text: panel.subtitle
                  color: muted; opacity: 0.6
                  font.family: "Segoe UI"; font.pointSize: 8
                }
                Canvas {
                  id: distCanvas
                  Layout.fillWidth: true; Layout.fillHeight: true
                  antialiasing: true
                  Connections { target: window; function onRepaintRequested(){ distCanvas.requestPaint() } }
                  onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    var shares = liveShares(panel)
                    if (panel.kind === "pie") drawDonut(ctx, width, height, shares, panel)
                    else                       drawBars(ctx, width, height, shares, panel)
                  }
                }
                Canvas {
                  id: legCanvas
                  Layout.fillWidth: true
                  Layout.minimumHeight: legendH
                  Layout.preferredHeight: legendH
                  property int legendH: {
                    var n = panel.names.length
                    var perRow = (n <= 4) ? n : 4
                    var rows = Math.ceil(n / Math.max(1, perRow))
                    return Math.max(34, rows * 28 + 10)
                  }
                  Connections { target: window; function onRepaintRequested(){ legCanvas.requestPaint() } }
                  onPaint: drawLegend(getContext("2d"), width, height, panel)
                }
              }
            }
          }
        }

        Item {
          Layout.fillWidth: true
          Layout.preferredHeight: 10
          Rectangle {
            anchors.left: parent.left; anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            height: 4; radius: 2; color: line
          }
          Rectangle {
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            height: 4; radius: 2
            gradient: Gradient {
              orientation: Gradient.Horizontal
              GradientStop { position: 0.0; color: accent }
              GradientStop { position: 1.0; color: accent2 }
            }
            width: parent.width * (totalEpochs > 0 ? (currentEpoch + progress) / Math.max(1, totalEpochs-1) : 0)
            Behavior on width { NumberAnimation { duration: 60; easing.type: Easing.Linear } }
          }
        }
      }
    }
  }

  // Recording window — only visible while recording. ScreenCapture sees only this
  // because it covers the screen (maximized + frameless + always-on-top).
  Window {
    id: recordWin
    visible: false
    width: 1280
    height: 720
    title: "Loom — Recording"
    color: bgDeep
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    Loader {
      anchors.fill: parent
      sourceComponent: recordWin.visible ? chartComponent : null
    }
    onClosing: if (window.recording) stopPlay()
  }
  ColumnLayout {
    anchors.fill: parent
    anchors.margins: 0
    spacing: 0

    // === chart region — instantiated via the shared chartComponent (see below) ===
    Loader {
      Layout.fillWidth: true
      Layout.fillHeight: true
      sourceComponent: chartComponent
    }

    // ---------- interactive scrubber ----------
    Rectangle {
      Layout.fillWidth: true
      Layout.preferredHeight: 44
      color: bgPanel
      Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: line }
      RowLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 12
        Text {
          text: "scrub:"
          color: muted
          font.family: "Consolas"; font.pointSize: 9
        }
        Slider {
          id: progressSlider
          Layout.fillWidth: true
          enabled: false
          from: 0; to: 1; value: 0; stepSize: 1
          onMoved: {
            currentEpoch = Math.round(value)
            progress = 1.0
            schedulePaint()
          }
        }
        Text {
          text: csvData ? ("epoch " + currentEpoch + " / " + (totalEpochs-1)) : "—"
          color: ink
          font.family: "Consolas"; font.pointSize: 9
        }
      }
    }

    // ---------- collapsible debug log (also not recorded) ----------
    Rectangle {
      Layout.fillWidth: true
      Layout.preferredHeight: 100
      color: "#04060c"
      Rectangle { anchors.top: parent.top; width: parent.width; height: 1; color: line }
      ScrollView {
        anchors.fill: parent
        anchors.margins: 8
        TextArea {
          text: debugText
          readOnly: true
          color: muted
          font.family: "Consolas"; font.pointSize: 8
          background: Rectangle { color: "transparent" }
        }
      }
    }
  }

  // =====================================================================
  // DRAWING — all hand-rolled Canvas2D, modern aesthetic
  // =====================================================================
  function formatLoss(v){
    if (!isFinite(v)) return "—"
    if (Math.abs(v) >= 100) return v.toFixed(2)
    if (Math.abs(v) >= 10)  return v.toFixed(3)
    if (Math.abs(v) >= 1)   return v.toFixed(4)
    return v.toExponential(3)
  }
  function yMapLoss(v, h){
    if (lossScale === "log"){
      var lv = Math.log10(Math.max(v, 1e-9))
      var lmn = Math.log10(Math.max(lossMin, 1e-9))
      var lmx = Math.log10(Math.max(lossMax, 1e-9))
      return h - (lv - lmn) / (lmx - lmn) * h
    } else {
      return h - (v - lossMin) / (lossMax - lossMin) * h
    }
  }

  function drawLoss(ctx, W, H){
    ctx.clearRect(0,0,W,H)
    if (!csvData) return
    // guard against zero/tiny canvases during layout transitions
    if (W < 120 || H < 60) return
    if (!isFinite(lossMin) || !isFinite(lossMax) || lossMax <= lossMin) return
    var padL = 64, padR = 22, padT = 14, padB = 30
    var pw = W - padL - padR, ph = H - padT - padB

    function xMap(e){ return padL + pw * e / Math.max(1, totalEpochs-1) }
    function yMap(v){ return padT + yMapLoss(v, ph) }
    var curX = xMap(currentEpoch - 1 + progress)
    var curEpReal = currentEpoch - 1 + progress    // fractional "now"

    // ---- ambient grid (faint, with cyan tinge near current x) ----
    ctx.lineWidth = 1
    for (var i=0;i<=5;i++){
      var y = padT + ph * i / 5
      ctx.strokeStyle = i === 0 || i === 5 ? line : "#141c2e"
      ctx.beginPath(); ctx.moveTo(padL, y + 0.5); ctx.lineTo(W - padR, y + 0.5); ctx.stroke()
      var v
      if (lossScale === "log"){
        var lmn = Math.log10(Math.max(lossMin, 1e-9))
        var lmx = Math.log10(Math.max(lossMax, 1e-9))
        v = Math.pow(10, lmx - (lmx - lmn) * i / 5)
      } else {
        v = lossMax - (lossMax - lossMin) * i / 5
      }
      ctx.fillStyle = muted
      ctx.font = "10px 'Consolas'"
      ctx.textAlign = "right"; ctx.textBaseline = "middle"
      ctx.fillText(formatLoss(v), padL - 8, y)
    }
    // vertical grid (sparse)
    var xticks = Math.min(8, Math.max(2, totalEpochs))
    for (var t=0;t<=xticks;t++){
      var xpx = padL + pw * t / xticks
      ctx.strokeStyle = "#0f1626"
      ctx.beginPath(); ctx.moveTo(xpx + 0.5, padT); ctx.lineTo(xpx + 0.5, padT + ph); ctx.stroke()
      var ex = Math.round(t * (totalEpochs-1) / Math.max(1,xticks))
      ctx.fillStyle = muted
      ctx.font = "10px 'Consolas'"
      ctx.textAlign = "center"; ctx.textBaseline = "top"
      ctx.fillText(String(ex), xpx, padT + ph + 6)
    }
    // axis caption
    ctx.fillStyle = muted; ctx.font = "9px 'Segoe UI'"
    ctx.textAlign = "right"; ctx.textBaseline = "bottom"
    ctx.fillText("EPOCH →", W - padR, padT + ph + 22)
    ctx.save(); ctx.translate(padL - 50, padT + ph/2); ctx.rotate(-Math.PI/2)
    ctx.textAlign = "center"; ctx.fillText("LOSS (" + lossScale + ")", 0, 0); ctx.restore()

    // ---- helper: build past-only point array (interpolates last point at exact curX) ----
    function pastPoints(arr){
      var pts = []
      var lastWhole = Math.floor(curEpReal)
      for (var e=0;e<=lastWhole;e++) pts.push({ x: xMap(e), y: yMap(arr[e]) })
      var frac = curEpReal - lastWhole
      if (frac > 0 && lastWhole + 1 < totalEpochs){
        var v = arr[lastWhole] * (1-frac) + arr[lastWhole+1] * frac
        pts.push({ x: curX, y: yMap(v) })
      } else if (pts.length === 0 && totalEpochs > 0){
        pts.push({ x: xMap(0), y: yMap(arr[0]) })
      }
      return pts
    }

    // ---- draw a series (past only) ----
    function drawSeries(arr, col){
      var pts = pastPoints(arr)
      if (pts.length === 0) return

      // NO area fill — lines only, for maximum clarity against the dark grid.

      // soft halo glow around the line
      ctx.strokeStyle = col + "33"
      ctx.lineWidth = 8
      ctx.lineCap = "round"; ctx.lineJoin = "round"
      ctx.beginPath()
      for (var j=0;j<pts.length;j++){
        if (j===0) ctx.moveTo(pts[j].x, pts[j].y); else ctx.lineTo(pts[j].x, pts[j].y)
      }
      ctx.stroke()

      // sharp bright line — clearly visible
      ctx.strokeStyle = col
      ctx.lineWidth = 2.5
      ctx.beginPath()
      for (var j3=0;j3<pts.length;j3++){
        if (j3===0) ctx.moveTo(pts[j3].x, pts[j3].y); else ctx.lineTo(pts[j3].x, pts[j3].y)
      }
      ctx.stroke()

      // pure-white core highlight (super thin, makes it pop)
      ctx.strokeStyle = "#ffffff"
      ctx.globalAlpha = 0.45
      ctx.lineWidth = 1
      ctx.beginPath()
      for (var jw=0;jw<pts.length;jw++){
        if (jw===0) ctx.moveTo(pts[jw].x, pts[jw].y); else ctx.lineTo(pts[jw].x, pts[jw].y)
      }
      ctx.stroke()
      ctx.globalAlpha = 1

      // comet tail — fade the last ~30 epochs to brighter
      var tailLen = Math.min(pts.length, 30)
      for (var ti = pts.length - tailLen; ti < pts.length - 1; ti++){
        if (ti < 0) continue
        var alpha = (ti - (pts.length - tailLen)) / tailLen
        ctx.strokeStyle = col
        ctx.globalAlpha = alpha * 0.9
        ctx.lineWidth = 2 + alpha * 1.5
        ctx.beginPath(); ctx.moveTo(pts[ti].x, pts[ti].y); ctx.lineTo(pts[ti+1].x, pts[ti+1].y); ctx.stroke()
      }
      ctx.globalAlpha = 1

      // leading-edge dot + pulse halo (deterministic — driven by epoch progress)
      var lp = pts[pts.length-1]
      if (!lp || !isFinite(lp.x) || !isFinite(lp.y)) return
      var pulseR = Math.max(2, 14 + 6 * Math.sin(curEpReal * 1.7))
      var halo = ctx.createRadialGradient(lp.x, lp.y, 0, lp.x, lp.y, pulseR)
      halo.addColorStop(0, col + "cc")
      halo.addColorStop(0.4, col + "33")
      halo.addColorStop(1, col + "00")
      ctx.fillStyle = halo
      ctx.beginPath(); ctx.arc(lp.x, lp.y, pulseR, 0, Math.PI*2); ctx.fill()

      ctx.fillStyle = "#ffffff"
      ctx.beginPath(); ctx.arc(lp.x, lp.y, 5.5, 0, Math.PI*2); ctx.fill()
      ctx.fillStyle = col
      ctx.beginPath(); ctx.arc(lp.x, lp.y, 4, 0, Math.PI*2); ctx.fill()

      // live value chip floating beside the dot
      ctx.font = "700 11px 'Consolas'"
      ctx.textBaseline = "middle"; ctx.textAlign = "left"
      var label = formatLoss(arr[Math.min(totalEpochs-1, Math.round(curEpReal))])
      var lblW = ctx.measureText(label).width + 12
      var lblX = Math.min(W - padR - lblW - 4, lp.x + 12)
      var lblY = lp.y
      ctx.fillStyle = "#0a0e1a"; ctx.globalAlpha = 0.85
      roundRect(ctx, lblX, lblY - 9, lblW, 18, 4); ctx.fill()
      ctx.globalAlpha = 1
      ctx.strokeStyle = col; ctx.lineWidth = 1; ctx.stroke()
      ctx.fillStyle = col
      ctx.fillText(label, lblX + 6, lblY + 0.5)
    }
    drawSeries(trainLoss, train)
    drawSeries(valLoss,   val)

    // ---- "horizon" stripe at the leading edge — vertical bright line + glow ----
    var horizonGrad = ctx.createLinearGradient(curX - 30, 0, curX + 2, 0)
    horizonGrad.addColorStop(0, "#22d3ee00")
    horizonGrad.addColorStop(1, "#22d3ee44")
    ctx.fillStyle = horizonGrad
    ctx.fillRect(curX - 30, padT, 32, ph)

    ctx.strokeStyle = accent + "aa"
    ctx.lineWidth = 1
    ctx.beginPath(); ctx.moveTo(curX + 0.5, padT); ctx.lineTo(curX + 0.5, padT + ph); ctx.stroke()

    // small "NOW" marker at top of horizon
    ctx.fillStyle = accent
    ctx.beginPath()
    ctx.moveTo(curX, padT - 3); ctx.lineTo(curX - 4, padT - 9); ctx.lineTo(curX + 4, padT - 9)
    ctx.closePath(); ctx.fill()

    // ---- subtle "future" pattern: faint diagonal hatching to suggest unknown territory ----
    var futStart = curX + 1, futEnd = W - padR
    if (futEnd > futStart){
      ctx.save()
      ctx.beginPath(); ctx.rect(futStart, padT, futEnd - futStart, ph); ctx.clip()
      ctx.strokeStyle = "#0e1626"
      ctx.lineWidth = 1
      for (var hx = futStart - ph; hx < futEnd; hx += 8){
        ctx.beginPath(); ctx.moveTo(hx, padT + ph); ctx.lineTo(hx + ph, padT); ctx.stroke()
      }
      ctx.restore()
      // soft "tbd" watermark
      ctx.fillStyle = "#1f2940"
      ctx.font = "700 11px 'Segoe UI'"
      ctx.textAlign = "center"; ctx.textBaseline = "middle"
      var midF = (futStart + futEnd) / 2
      ctx.fillText("· yet to unfold ·", midF, padT + ph/2)
    }

    // ---- in-chart legend (top-left, ranked) ----
    ctx.font = "700 11px 'Consolas'"
    ctx.textBaseline = "middle"; ctx.textAlign = "left"
    ctx.fillStyle = train
    ctx.beginPath(); ctx.arc(padL + 8, padT + 10, 4, 0, Math.PI*2); ctx.fill()
    ctx.fillStyle = ink; ctx.fillText("train", padL + 18, padT + 10)
    ctx.fillStyle = val
    ctx.beginPath(); ctx.arc(padL + 64, padT + 10, 4, 0, Math.PI*2); ctx.fill()
    ctx.fillStyle = ink; ctx.fillText("val", padL + 74, padT + 10)
  }

  // -- DONUT (animated pie with shimmer + glow) --
  function drawDonut(ctx, W, H, shares, panel){
    // guard against zero-sized canvas (happens during layout transitions)
    if (W < 40 || H < 40) return
    var cx = W * 0.5, cy = H * 0.52
    var rOuter = Math.max(8, Math.min(W * 0.9, H * 1.3) * 0.38)
    var rInner = Math.max(4, rOuter * 0.62)
    var ringMid = (rOuter + rInner) / 2
    var ringW = Math.max(2, rOuter - rInner)

    var total = shares.reduce(function(a,b){ return a+b }, 0)
    if (total <= 0){
      ctx.fillStyle = muted; ctx.textAlign = "center"
      ctx.font = "14px 'Segoe UI'"
      ctx.fillText("waiting for signal…", cx, cy); return
    }

    // ---- outer bloom halo
    var bloom = ctx.createRadialGradient(cx, cy, rInner * 0.5, cx, cy, rOuter * 1.4)
    bloom.addColorStop(0, "#22d3ee00")
    bloom.addColorStop(0.5, "#22d3ee14")
    bloom.addColorStop(1, "#22d3ee00")
    ctx.fillStyle = bloom
    ctx.beginPath(); ctx.arc(cx, cy, rOuter * 1.4, 0, Math.PI*2); ctx.fill()

    // ---- recessed ring backdrop
    ctx.strokeStyle = bgRaised
    ctx.lineWidth = ringW + 4
    ctx.beginPath(); ctx.arc(cx, cy, ringMid, 0, Math.PI*2); ctx.stroke()

    // ---- dominant scan
    var domIdx = 0, domVal = 0
    for (var k=0;k<shares.length;k++) if (shares[k] > domVal){ domVal = shares[k]; domIdx = k }

    // ---- arc segments with subtle gap
    var startA = -Math.PI/2
    var gap = Math.min(0.018, Math.PI*2 / Math.max(8, shares.length*4))
    for (var i=0;i<shares.length;i++){
      if (shares[i] <= 0){ continue }
      var sweep = shares[i] / total * Math.PI * 2
      var a0 = startA + gap/2
      var a1 = startA + sweep - gap/2
      if (a1 > a0){
        // wide halo behind arc
        ctx.strokeStyle = panel.colors[i] + "33"
        ctx.lineWidth = ringW + 6
        ctx.lineCap = "butt"
        ctx.beginPath(); ctx.arc(cx, cy, ringMid, a0, a1); ctx.stroke()

        // arc proper
        ctx.strokeStyle = panel.colors[i]
        ctx.lineWidth = ringW
        ctx.beginPath(); ctx.arc(cx, cy, ringMid, a0, a1); ctx.stroke()

        // inner rim highlight
        ctx.strokeStyle = "#ffffff"
        ctx.globalAlpha = 0.18
        ctx.lineWidth = ringW * 0.35
        ctx.beginPath(); ctx.arc(cx, cy, rOuter - ringW*0.18, a0, a1); ctx.stroke()
        ctx.globalAlpha = 1
      }
      startA += sweep
    }

    // ---- dominant slice extra glow ring (pulsing, deterministic)
    var phase = (currentEpoch + progress) * 0.6
    var pulse = 0.5 + 0.5 * Math.sin(phase)
    var sA = -Math.PI/2
    for (var d=0; d<domIdx; d++) sA += shares[d] / total * Math.PI * 2
    var eA = sA + shares[domIdx] / total * Math.PI * 2
    ctx.strokeStyle = panel.colors[domIdx]
    ctx.globalAlpha = 0.25 + 0.35 * pulse
    ctx.lineWidth = ringW + 10
    ctx.beginPath(); ctx.arc(cx, cy, ringMid, sA + gap/2, eA - gap/2); ctx.stroke()
    ctx.globalAlpha = 1

    // ---- inner glass disc
    var innerGrad = ctx.createRadialGradient(cx, cy - rInner*0.3, 0, cx, cy, rInner)
    innerGrad.addColorStop(0, "#172037")
    innerGrad.addColorStop(0.65, "#0f1626")
    innerGrad.addColorStop(1, "#0a0e1a")
    ctx.fillStyle = innerGrad
    ctx.beginPath(); ctx.arc(cx, cy, rInner - 2, 0, Math.PI*2); ctx.fill()
    // subtle inner ring
    ctx.strokeStyle = panel.colors[domIdx] + "44"
    ctx.lineWidth = 1
    ctx.beginPath(); ctx.arc(cx, cy, rInner - 1, 0, Math.PI*2); ctx.stroke()

    // ---- centre label (large dominant name)
    ctx.textAlign = "center"; ctx.textBaseline = "middle"
    ctx.fillStyle = muted
    ctx.font = "700 9px 'Segoe UI'"
    ctx.fillText("DOMINANT", cx, cy - rInner * 0.45)
    ctx.fillStyle = panel.colors[domIdx]
    var nm = panel.names[domIdx] || ""
    var fontSize = nm.length > 12 ? 16 : (nm.length > 8 ? 20 : 24)
    ctx.font = "700 " + fontSize + "px 'Segoe UI'"
    ctx.fillText(nm, cx, cy - 2)
    ctx.fillStyle = ink
    ctx.font = "300 20px 'Consolas'"
    ctx.fillText((domVal*100).toFixed(1) + "%", cx, cy + 22)

    // ---- ticks around outer edge (cosmetic)
    ctx.strokeStyle = "#1f2940"
    ctx.lineWidth = 1
    for (var tk=0; tk<48; tk++){
      var ta = tk / 48 * Math.PI*2
      var r1 = rOuter + 4, r2 = rOuter + (tk % 4 === 0 ? 9 : 6)
      ctx.beginPath()
      ctx.moveTo(cx + Math.cos(ta)*r1, cy + Math.sin(ta)*r1)
      ctx.lineTo(cx + Math.cos(ta)*r2, cy + Math.sin(ta)*r2)
      ctx.stroke()
    }
  }

  // Universal legend — works for pies and bars.
  // For bars, items are sorted desc to match the on-chart chip numbers.
  function drawLegend(ctx, W, H, panel){
    ctx.clearRect(0,0,W,H)
    var n = panel.names.length
    var shares = liveShares(panel)

    // Build rows. For bars, sort desc so legend rank matches chip number.
    var rows = []
    for (var i=0;i<n;i++) rows.push({ n: panel.names[i], c: panel.colors[i], v: shares[i] })
    if (panel.kind === "bars") rows.sort(function(a,b){ return b.v - a.v })

    // Prefer fewer rows: pack up to 4 items per row.
    var cols
    if      (n <= 1) cols = 1
    else if (n <= 4) cols = n          // 2, 3, 4 → single row
    else if (n <= 8) cols = 4          // 5..8 → 2 rows of 4
    else             cols = 4          // 9+   → 3+ rows of 4
    var colW = (W - 8) / cols
    var rowH = 24
    var rowsCount = Math.ceil(n / cols)
    // vertical-centre if rows fit
    var startY = Math.max(2, (H - rowsCount*rowH) / 2)

    ctx.textBaseline = "middle"
    for (var k=0;k<n;k++){
      var c = k % cols, r = Math.floor(k / cols)
      var x = c * colW + 6
      var y = startY + r * rowH + rowH/2

      // PILL background — gives high contrast against panel bg, color-tinted
      var pillH = rowH - 4
      var pillX = x, pillY = y - pillH/2, pillW = colW - 12
      ctx.fillStyle = "#0a0f1c"
      roundRect(ctx, pillX, pillY, pillW, pillH, pillH/2); ctx.fill()
      // colored left edge bar
      ctx.fillStyle = rows[k].c
      ctx.beginPath()
      ctx.moveTo(pillX + pillH/2, pillY)
      ctx.lineTo(pillX + pillH/2 + 4, pillY)
      ctx.lineTo(pillX + pillH/2 + 4, pillY + pillH)
      ctx.lineTo(pillX + pillH/2, pillY + pillH)
      ctx.arc(pillX + pillH/2, pillY + pillH/2, pillH/2, Math.PI/2, -Math.PI/2)
      ctx.closePath(); ctx.fill()

      // colored chip — numbered for bars, solid dot for pies
      ctx.fillStyle = rows[k].c
      ctx.beginPath(); ctx.arc(x + pillH/2, y, pillH/2 - 3, 0, Math.PI*2); ctx.fill()
      if (panel.kind === "bars"){
        ctx.fillStyle = "#06090f"
        ctx.font = "700 9px 'Segoe UI'"
        ctx.textAlign = "center"
        ctx.fillText(String(k+1), x + pillH/2, y + 0.5)
      }

      // name — high-contrast white, truncate cleanly
      ctx.fillStyle = "#ffffff"
      ctx.font = "700 11.5px 'Segoe UI'"
      ctx.textAlign = "left"; ctx.textBaseline = "middle"
      var nameStart = x + pillH + 4
      var pctText = (rows[k].v*100).toFixed(1) + "%"
      var pctW = ctx.measureText(pctText).width + 12
      var nameMax = (pillX + pillW) - nameStart - pctW - 4
      var nm = rows[k].n
      ctx.save()
      ctx.beginPath(); ctx.rect(nameStart, y - rowH/2, nameMax, rowH); ctx.clip()
      ctx.fillText(nm, nameStart, y)
      ctx.restore()

      // live percentage — colored in the entry's color, right-aligned in pill
      ctx.fillStyle = rows[k].c
      ctx.font = "700 11.5px 'Consolas'"
      ctx.textAlign = "right"
      ctx.fillText(pctText, pillX + pillW - 10, y)
    }
  }

  // -- BARS (sorted desc, animated heights, indices below — full names live in legend) --
  function drawBars(ctx, W, H, shares, panel){
    var rows = []
    for (var i=0;i<shares.length;i++)
      rows.push({ v: shares[i], n: panel.names[i], c: panel.colors[i], origIdx: i })
    rows.sort(function(a,b){ return b.v - a.v })

    var padL = 14, padR = 14, padT = 18, padB = 30
    var pw = W - padL - padR, ph = H - padT - padB
    var n = rows.length
    var gap = Math.max(4, Math.min(10, pw / (n*8)))
    var bw = Math.max(10, (pw - gap*(n-1)) / n)
    var maxV = Math.max(0.001, rows[0].v)
    var yScale = ph / Math.max(maxV * 1.18, 0.001)

    // subtle baseline rail
    ctx.fillStyle = bgRaised
    ctx.fillRect(padL, padT + ph + 1, pw, 2)

    for (var k=0;k<n;k++){
      var x = padL + k * (bw + gap)
      var h = Math.max(2, rows[k].v * yScale)
      var y = padT + ph - h
      var c = rows[k].c

      // soft glow halo behind dominant bars (top 3)
      if (k < 3){
        var glow = ctx.createRadialGradient(x + bw/2, y + 8, 0, x + bw/2, y + 8, bw * 1.4)
        glow.addColorStop(0, c + "44")
        glow.addColorStop(1, c + "00")
        ctx.fillStyle = glow
        ctx.fillRect(x - bw*0.6, y - 8, bw * 2.2, h + 16)
      }

      // bar — vertical gradient, rounded top corners only
      var grad = ctx.createLinearGradient(0, y, 0, y + h)
      grad.addColorStop(0, c)
      grad.addColorStop(0.55, c + "cc")
      grad.addColorStop(1, c + "44")
      ctx.fillStyle = grad
      roundTopRect(ctx, x, y, bw, h, Math.min(6, bw/3))
      ctx.fill()

      // bright top edge (rim light)
      ctx.fillStyle = "#ffffff"
      ctx.globalAlpha = 0.5
      ctx.fillRect(x + 1, y, bw - 2, 1.2)
      ctx.globalAlpha = 1

      // top accent stripe
      ctx.fillStyle = c
      ctx.fillRect(x, y - 2, bw, 2)

      // value label above bar (no clash — bars are sized for this)
      ctx.fillStyle = ink
      ctx.font = "700 11.5px 'Consolas'"
      ctx.textAlign = "center"; ctx.textBaseline = "bottom"
      ctx.fillText((rows[k].v*100).toFixed(1) + "%", x + bw/2, y - 5)

      // numbered colored chip BELOW bar (legend below decodes the number)
      var chipR = Math.min(11, bw/2 - 2)
      var chipY = padT + ph + 14
      ctx.fillStyle = c
      ctx.beginPath(); ctx.arc(x + bw/2, chipY, chipR, 0, Math.PI*2); ctx.fill()
      ctx.fillStyle = "#06090f"
      ctx.font = "700 10px 'Segoe UI'"
      ctx.textAlign = "center"; ctx.textBaseline = "middle"
      ctx.fillText(String(k+1), x + bw/2, chipY + 0.5)
    }
  }
  function roundTopRect(ctx, x, y, w, h, r){
    r = Math.min(r, w/2, h/2)
    ctx.beginPath()
    ctx.moveTo(x, y + h)
    ctx.lineTo(x, y + r); ctx.arcTo(x, y, x + r, y, r)
    ctx.lineTo(x + w - r, y); ctx.arcTo(x + w, y, x + w, y + r, r)
    ctx.lineTo(x + w, y + h)
    ctx.closePath()
  }
  function roundRect(ctx, x, y, w, h, r){
    if (h < 1) h = 1
    r = Math.min(r, w/2, h/2)
    ctx.beginPath()
    ctx.moveTo(x+r, y)
    ctx.lineTo(x+w-r, y); ctx.arcTo(x+w, y, x+w, y+r, r)
    ctx.lineTo(x+w, y+h-r); ctx.arcTo(x+w, y+h, x+w-r, y+h, r)
    ctx.lineTo(x+r, y+h); ctx.arcTo(x, y+h, x, y+h-r, r)
    ctx.lineTo(x, y+r); ctx.arcTo(x, y, x+r, y, r)
    ctx.closePath()
  }

  // press Escape to abort recording at any time
  Shortcut {
    sequence: "Escape"
    onActivated: if (window.recording) stopPlay()
  }

  // bootstrap a paint pass
  Component.onCompleted: { schedulePaint(); log("Loom Log Studio ready.") }
}
