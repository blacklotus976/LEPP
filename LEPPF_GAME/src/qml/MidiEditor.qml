
import QtQuick 6.5
import QtQuick.Controls 6.5
import QtQuick.Window 6.5
import QtQuick.Dialogs 6.5
import QtQuick.Layouts 6.5
import Qt.labs.folderlistmodel 2.15
import QtQml.Models

// ═══════════════════════════════════════════════════════════════════════════════
//  LEPP  ·  PROFESSIONAL MIDI / BEAT EDITOR
//
//  Mode 0  MIDI EDITOR  — falling notes piano roll, piano keyboard horizontal
//                         at the BOTTOM, grid scrolls up (notes fall toward keys)
//  Mode 1  BEAT MAKER   — horizontal lanes, time→right, piano vertical on LEFT
//                         with independent vertical scrollbar
//
//  New in this version
//  ───────────────────
//  • Line Tool (L)  : drag to define start/end → places grid-snapped notes
//                     along that straight line in pitch space
//  • Curve Tool (C) : free-hand stroke captured as points; notes placed at
//                     each grid cell following Catmull-Rom interpolation of the
//                     drawn path — creates organic melodic gestures in one move
//  • Multi-note paste anchor: copy 2+ notes → Ctrl+V → click anywhere in the
//    grid to set the paste origin; single-note paste goes to playhead directly
//  • Duplicate (toolbar ⊕): copies selected region immediately after itself
//  • Velocity editing in velocity lane (drag up/down per bar)
//  • Clean empty slate on load — no pre-built demo pattern
//  • Blinking "CLICK TO PASTE" indicator when awaiting anchor
//  • Minimap with viewport indicator and click-to-seek
//  • Beat view: independent time ruler + vertical scroll for all 88 keys
//  • MIDI/Beat: both views share same notes[] — switching is seamless
// ═══════════════════════════════════════════════════════════════════════════════

ApplicationWindow {
    id: root
    width:  1800
    height: 960
    minimumWidth:  1000
    minimumHeight: 640
    title:   "LEPP Piano | MIDI · Beat Editor"
    visible: true
    color:   "#080810"

    // ── Host skeleton mirrors ─────────────────────────────────────────────────
    property var config:        ({})
    property var whiteKeys:     []
    property var blackKeys:     []
    property var keyMap:        ({})
    property var keyRects:      ({})
    property var activePlugins: []

    // ── View ──────────────────────────────────────────────────────────────────
    property int viewMode: 0   // 0=MIDI  1=BEAT

    // ── Music data ────────────────────────────────────────────────────────────
    readonly property int pPQ: 480
    property int  bpm:          120
    property int  totalBars:    8
    property int  beatsPerBar:  4
    property int  subdivision:  4
    property bool snapEnabled:  true
    property var  notes:        []
    property int  _uid:         0

    property real cellTicks:  pPQ / subdivision
    property real totalTicks: totalBars * beatsPerBar * pPQ

    // ── Transport ─────────────────────────────────────────────────────────────
    property bool isPlaying:    false
    property bool isRecording:  false
    property bool loopEnabled:  true
    property real playheadTick: 0.0
    property var  _sounding:    []

    // ── Editing ───────────────────────────────────────────────────────────────
    property string activeTool:         "draw"
    property int    drawVelocity:       100
    property var    selectedIds:        []
    property var    clipboard:          []
    property bool   awaitingPasteAnchor: false

    // ── Zoom / layout ─────────────────────────────────────────────────────────
    property real pxPerTick: 0.13
    property real rowH:      18
    property real laneH:     48
    property real pianoKeyW: 76
    property real pianoKeyH: 80

    // ── MIDI helpers ──────────────────────────────────────────────────────────
    readonly property int mIDI_LO: 21
    readonly property int mIDI_HI: 108
    readonly property int n_ROWS:  88

    function pitchToRow(p) { return p - mIDI_LO }
    function rowToPitch(r) { return r + mIDI_LO  }
    function isBlack(p)    { return [1,3,6,8,10].indexOf(p%12) !== -1 }
    function noteLabel(p) {
        var n=["C","C#","D","D#","E","F","F#","G","G#","A","A#","B"]
        return n[p%12]+(Math.floor(p/12)-1)
    }
    function snap(t) {
        if (!snapEnabled) return t
        return Math.round(t/cellTicks)*cellTicks
    }

    // ─────────────────────────────────────────────────────────────────────────
    // NOTE CRUD
    // ─────────────────────────────────────────────────────────────────────────
    function addNote(pitch, tick, dur, vel) {
        tick  = snap(tick)
        pitch = Math.max(mIDI_LO, Math.min(mIDI_HI, pitch))
        for (var i=0;i<notes.length;i++) {
            if (notes[i].pitch===pitch && Math.abs(notes[i].tick-tick)<2) return
        }
        var arr=notes.slice()
        arr.push({id:_uid++,pitch:pitch,tick:tick,
                  dur:dur>0?dur:cellTicks,
                  vel:vel>0?vel:drawVelocity,
                  muted:false,selected:false})
        notes=arr; rc()
    }

    function removeById(id) {
        notes=notes.filter(function(n){return n.id!==id}); rc()
    }

    function clearSel() {
        notes=notes.map(function(n){n.selected=false;return n})
        selectedIds=[]; rc()
    }

    function selectAll() {
        notes=notes.map(function(n){n.selected=true;return n})
        selectedIds=notes.map(function(n){return n.id}); rc()
    }

    function deleteSelected() {
        notes=notes.filter(function(n){return !n.selected})
        selectedIds=[]; rc()
    }

    function copySelected() {
        clipboard=notes.filter(function(n){return n.selected})
                        .map(function(n){return Object.assign({},n)})
        if (clipboard.length>0)
            toast(clipboard.length===1
                  ? "Copied 1 note — Ctrl+V to paste"
                  : "Copied "+clipboard.length+" notes — Ctrl+V then click paste origin")
    }

    function cutSelected() { copySelected(); deleteSelected() }

    function initiatePaste() {
        if (!clipboard.length) return
        if (clipboard.length===1) {
            _doPaste(snap(playheadTick), clipboard[0].pitch)
        } else {
            awaitingPasteAnchor=true
            toast("Click in the grid to set paste anchor")
        }
    }

    function _doPaste(anchorTick, anchorPitch) {
        if (!clipboard.length) return
        var minT=clipboard.reduce(function(m,n){return Math.min(m,n.tick)},Infinity)
        var minP=clipboard.reduce(function(m,n){return Math.min(m,n.pitch)},999)
        clearSel()
        var arr=notes.slice()
        clipboard.forEach(function(n){
            var np=Math.max(mIDI_LO,Math.min(mIDI_HI,anchorPitch+(n.pitch-minP)))
            arr.push({id:_uid++,pitch:np,
                      tick:anchorTick+(n.tick-minT),
                      dur:n.dur,vel:n.vel,muted:false,selected:true})
        })
        notes=arr
        selectedIds=notes.filter(function(n){return n.selected}).map(function(n){return n.id})
        awaitingPasteAnchor=false
        toast("Pasted "+clipboard.length+" notes"); rc()
    }

    function quantizeSelected() {
        notes=notes.map(function(n){
            if(!n.selected) return n
            n.tick=snap(n.tick)
            n.dur=Math.max(cellTicks/4,snap(n.dur))
            return n
        }); rc()
    }

    function transposeSelected(st) {
        notes=notes.map(function(n){
            if(!n.selected) return n
            n.pitch=Math.max(mIDI_LO,Math.min(mIDI_HI,n.pitch+st))
            return n
        }); rc()
    }

    function muteToggle() {
        notes=notes.map(function(n){
            if(n.selected) n.muted=!n.muted; return n
        }); rc()
    }

    function reverseSelected() {
        var sel=notes.filter(function(n){return n.selected})
        if(!sel.length) return
        var minT=sel.reduce(function(m,n){return Math.min(m,n.tick)},Infinity)
        var maxT=sel.reduce(function(m,n){return Math.max(m,n.tick+n.dur)},0)
        notes=notes.map(function(n){
            if(!n.selected) return n
            n.tick=minT+(maxT-(n.tick+n.dur)); return n
        }); rc()
    }

    function stretchSelected(f) {
        var sel=notes.filter(function(n){return n.selected})
        if(!sel.length) return
        var minT=sel.reduce(function(m,n){return Math.min(m,n.tick)},Infinity)
        notes=notes.map(function(n){
            if(!n.selected) return n
            n.tick=minT+(n.tick-minT)*f
            n.dur=Math.max(1,n.dur*f)
            return n
        }); rc()
    }

    function duplicateSelected() {
        var sel=notes.filter(function(n){return n.selected})
        if(!sel.length) return
        var maxT=sel.reduce(function(m,n){return Math.max(m,n.tick+n.dur)},0)
        var minT=sel.reduce(function(m,n){return Math.min(m,n.tick)},Infinity)
        clearSel()
        var arr=notes.slice()
        sel.forEach(function(n){
            arr.push({id:_uid++,pitch:n.pitch,tick:n.tick+(maxT-minT),
                      dur:n.dur,vel:n.vel,muted:false,selected:true})
        })
        notes=arr
        selectedIds=notes.filter(function(n){return n.selected}).map(function(n){return n.id})
        rc()
    }

    function rc() {
        pianoRollCanvas.requestPaint()
        velCanvas.requestPaint()
        beatCanvas.requestPaint()
        miniMapCanvas.requestPaint()
        bottomPianoCanvas.requestPaint()
        leftPianoCanvas.requestPaint()
        beatRulerCanvas.requestPaint()
    }

    function toast(msg) {
        toastTxt.text=msg; toastBox.opacity=1; toastBox.visible=true; toastHideTimer.restart()
    }

    // ─────────────────────────────────────────────────────────────────────────
    // TRANSPORT
    // ─────────────────────────────────────────────────────────────────────────
    property var _noteOffQueue: []

    function play()  { isPlaying=true;  playTick.start() }
    function pause() { isPlaying=false; playTick.stop(); _allOff() }
    function stop()  {
        isPlaying=false; playTick.stop(); _allOff()
        playheadTick=0; rc(); _autoScroll(0)
    }

    function _allOff() {
        _sounding.forEach(function(id){
            var n=notes.find(function(x){return x.id===id})
            if(n&&backend) backend.note_off(noteLabel(n.pitch))
        })
        _sounding=[]; _noteOffQueue=[]
    }

    function _autoScroll(tick) {
        var px=tick*pxPerTick
        if (viewMode===0) {
            if(px<gridFlickH.contentX||px>gridFlickH.contentX+gridFlickH.width-60)
                gridFlickH.contentX=Math.max(0,px-gridFlickH.width*0.2)
        } else {
            if(px<gridFlickB.contentX||px>gridFlickB.contentX+gridFlickB.width-60)
                gridFlickB.contentX=Math.max(0,px-gridFlickB.width*0.2)
        }
    }

    Timer {
        id: playTick; interval:14; repeat:true; running:false
        onTriggered: {
            var spb=60.0/bpm, tps=pPQ/spb
            var adv=(interval/1000.0)*tps, prev=playheadTick
            playheadTick+=adv
            if (playheadTick>=totalTicks) {
                if(loopEnabled){ playheadTick-=totalTicks; _sounding=[]; _noteOffQueue=[] }
                else { stop(); return }
            }
            notes.forEach(function(n){
                if(n.muted) return
                if(n.tick>=prev&&n.tick<playheadTick&&_sounding.indexOf(n.id)===-1){
                    if(backend) backend.note_on(noteLabel(n.pitch))
                    var s=_sounding.slice(); s.push(n.id); _sounding=s
                    _noteOffQueue.push({id:n.id,pitch:n.pitch,at:Date.now()+(n.dur/tps)*1000})
                    if(!noteOffTimer.running) noteOffTimer.start()
                }
            })
            rc(); _autoScroll(playheadTick)
        }
    }

    Timer {
        id: noteOffTimer; interval:7; repeat:true
        onTriggered: {
            var now=Date.now()
            _noteOffQueue=_noteOffQueue.filter(function(e){
                if(now>=e.at){
                    if(backend) backend.note_off(noteLabel(e.pitch))
                    _sounding=_sounding.filter(function(x){return x!==e.id})
                    return false
                }
                return true
            })
            if(!_noteOffQueue.length) stop()
        }
    }

    function previewPitch(p) {
        if(backend) backend.note_on(noteLabel(p))
        _noteOffQueue.push({id:-1,pitch:p,at:Date.now()+430})
        if(!noteOffTimer.running) noteOffTimer.start()
    }

    // ─────────────────────────────────────────────────────────────────────────
    // LINE / CURVE STROKE → NOTES
    // ─────────────────────────────────────────────────────────────────────────
    function strokeToNotes(pts, isCurve) {
        if (pts.length<2) return
        var startT=snap(pts[0].x/pxPerTick)
        var endT  =snap(pts[pts.length-1].x/pxPerTick)
        if (endT<=startT) endT=startT+cellTicks

        function yAtFrac(frac) {
            if (!isCurve) {
                return pts[0].y+frac*(pts[pts.length-1].y-pts[0].y)
            }
            var idx=frac*(pts.length-1)
            var i0=Math.max(0,Math.min(pts.length-2,Math.floor(idx)))
            var t2=idx-i0
            var p0=pts[Math.max(0,i0-1)], p1=pts[i0]
            var p2=pts[Math.min(pts.length-1,i0+1)], p3=pts[Math.min(pts.length-1,i0+2)]
            return 0.5*((-p0.y+3*p1.y-3*p2.y+p3.y)*t2*t2*t2
                       +(2*p0.y-5*p1.y+4*p2.y-p3.y)*t2*t2
                       +(-p0.y+p2.y)*t2)+p1.y
        }

        function pitchAt(frac) {
            var y=yAtFrac(frac)
            var r=n_ROWS-1-Math.floor(y/rowH)
            return rowToPitch(Math.max(0,Math.min(n_ROWS-1,r)))
        }

        var t=startT
        while(t<=endT+0.1) {
            var frac=(endT===startT)?0:(t-startT)/(endT-startT)
            addNote(pitchAt(frac),t,cellTicks,drawVelocity)
            t+=cellTicks
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // HARDWARE MONITOR POPUP  (identical to Main.qml)
    // ─────────────────────────────────────────────────────────────────────────
    Popup {
        id: loadMonitorPopup
        width:400; height:550
        x:(root.width-width)/2; y:60
        modal:false
        background:Rectangle{color:"#0a0a0e";border.color:"#00ffff";radius:8;border.width:1}

        property real currentFps:60.0; property real frameDeltaMs:16.6
        property string cpuName:"Scanning..."; property string cpuLoad:"0%"
        property string ramLoad:"0 GB / 0 GB"; property string capturedDeviceType:""
        property int sessionChoice:-1

        ListModel { id:gpuModel }
        FrameAnimation { id:frameTracker; running:loadMonitorPopup.visible
            onTriggered:{loadMonitorPopup.currentFps=loadMonitorPopup.currentFps*0.9+(1.0/frameTime)*0.1
                         loadMonitorPopup.frameDeltaMs=frameTime*1000}}
        Timer{interval:1000;repeat:true;running:loadMonitorPopup.visible&&backend;onTriggered:backend.requestSystemStats()}
        Connections{target:backend;function onSystemStatsUpdated(j){
            var s=JSON.parse(j);loadMonitorPopup.cpuName=s.cpu.name;loadMonitorPopup.cpuLoad=s.cpu.load
            loadMonitorPopup.ramLoad=s.ram.load+" ("+s.ram.percent+")"
            if(gpuModel.count!==s.gpus.length){gpuModel.clear();for(var i=0;i<s.gpus.length;i++)gpuModel.append(s.gpus[i])}
            else{for(var j=0;j<s.gpus.length;j++){gpuModel.setProperty(j,"load",s.gpus[j].load);gpuModel.setProperty(j,"temp",s.gpus[j].temp);gpuModel.setProperty(j,"vram",s.gpus[j].vram)}}}}
        Popup{id:rstToast;x:(parent.width-width)/2;y:parent.height-50;width:260;height:35
            background:Rectangle{color:"#00ffff";radius:6}
            Label{text:"Settings saved. Restart LEPP to apply.";color:"black";font.bold:true;anchors.centerIn:parent}
            Timer{id:rstTimer;interval:3000;onTriggered:rstToast.close()}
            function show(){open();rstTimer.restart()}}
        ColumnLayout{anchors.fill:parent;anchors.margins:15;spacing:10
            Label{text:"HARDWARE PROFILER";color:"#00ffff";font.bold:true;Layout.alignment:Qt.AlignHCenter}
            Rectangle{Layout.fillWidth:true;height:1;color:"#333"}
            ScrollView{Layout.fillWidth:true;Layout.fillHeight:true;clip:true;ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
                ColumnLayout{width:parent.width;spacing:14
                    ColumnLayout{Layout.fillWidth:true;spacing:2
                        Label{text:"GUI & RENDER THREAD (QML)";color:"#aaa";font.pixelSize:10;font.bold:true}
                        RowLayout{Label{text:"Framerate:";color:"white";Layout.fillWidth:true}Label{text:Math.round(loadMonitorPopup.currentFps)+" FPS";color:"#33ffbb";font.bold:true;font.family:"Monospace"}}
                        RowLayout{Label{text:"Frame Time:";color:"white";Layout.fillWidth:true}Label{text:loadMonitorPopup.frameDeltaMs.toFixed(1)+" ms";color:"#33ffbb";font.bold:true;font.family:"Monospace"}}
                        Rectangle{Layout.fillWidth:true;height:1;color:"#222"}
                        RowLayout{Label{text:"Active Renderer:";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}
                            Label{text:GraphicsInfo.api===GraphicsInfo.Software?"Software/CPU":GraphicsInfo.api===GraphicsInfo.OpenGL?"OpenGL":GraphicsInfo.api===GraphicsInfo.Direct3D11?"Direct3D 11":GraphicsInfo.api===GraphicsInfo.Direct3D12?"Direct3D 12":GraphicsInfo.api===GraphicsInfo.Vulkan?"Vulkan":"Unknown";color:"white";font.bold:true;font.pixelSize:11;font.family:"Monospace"}}
                        RowLayout{Label{text:"Active Device:";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}
                            Label{text:GraphicsInfo.renderableType===GraphicsInfo.SurfaceTexture?"Unknown":GraphicsInfo.renderableType===GraphicsInfo.Window?"Window Render":GraphicsInfo.renderableType;onTextChanged:loadMonitorPopup.capturedDeviceType=text;color:"white";font.bold:true;font.pixelSize:11;font.family:"Monospace"}}}
                    Rectangle{Layout.fillWidth:true;height:1;color:"#222"}
                    ColumnLayout{Layout.fillWidth:true;spacing:2
                        Label{text:"CPU: "+loadMonitorPopup.cpuName;color:"#aaa";font.pixelSize:10;font.bold:true}
                        RowLayout{Label{text:"Load:";color:"white";Layout.fillWidth:true}Label{text:loadMonitorPopup.cpuLoad;color:"#ffcc00";font.bold:true;font.family:"Monospace"}}
                        RowLayout{Label{text:"RAM:";color:"white";Layout.fillWidth:true}Label{text:loadMonitorPopup.ramLoad;color:"white";font.bold:true;font.family:"Monospace"}}}
                    Rectangle{Layout.fillWidth:true;height:1;color:"#222"}
                    Label{text:"GRAPHICS ACCELERATORS";color:"#aaa";font.pixelSize:10;font.bold:true}
                    Repeater{model:gpuModel;delegate:Rectangle{id:gpuDel;Layout.fillWidth:true;height:120;color:"#1a1a1a";radius:6;border.color:"#333"
                        property bool isSel:{if(loadMonitorPopup.sessionChoice===-1){if(loadMonitorPopup.capturedDeviceType==="Window Render")return model.index===0;return loadMonitorPopup.capturedDeviceType===String(model.index)}return model.index===loadMonitorPopup.sessionChoice}
                        ColumnLayout{anchors.fill:parent;anchors.margins:10;spacing:2
                            RowLayout{Label{text:"GPU "+model.index+": "+model.name;color:"white";font.bold:true;font.pixelSize:11;Layout.fillWidth:true;elide:Text.ElideRight}
                                Button{text:gpuDel.isSel?"Selected ✓":"Set Default";scale:0.8;enabled:!gpuDel.isSel;palette.buttonText:gpuDel.isSel?"#33ffbb":"white";onClicked:{loadMonitorPopup.sessionChoice=model.index;backend.setDefaultGpu(model.index);rstToast.show()}}}
                            RowLayout{Label{text:"Load:";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}Label{text:model.load;color:"#ffcc00";font.bold:true;font.pixelSize:12;font.family:"Monospace"}}
                            RowLayout{Label{text:"Temp:";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}Label{text:model.temp;color:"white";font.bold:true;font.pixelSize:12;font.family:"Monospace"}}
                            RowLayout{Label{text:"VRAM:";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}Label{text:model.vram;color:"white";font.bold:true;font.pixelSize:12;font.family:"Monospace"}}}}}}}
            Button{text:"Close";Layout.alignment:Qt.AlignRight;onClicked:loadMonitorPopup.close()}}
    }

    // ─────────────────────────────────────────────────────────────────────────
    // GRAPHICS / VIEW SETTINGS POPUP
    // ─────────────────────────────────────────────────────────────────────────
    Popup {
        id: graphicsPopup
        x:parent.width-width-20; y:60; width:360
        height:Math.min(700,root.height-80)
        modal:true; focus:true
        closePolicy:Popup.CloseOnEscape|Popup.CloseOnPressOutside
        background:Rectangle{color:"#111118";border.color:"#00e5ff";radius:10}

        ColumnLayout {
            anchors.fill:parent; anchors.margins:16; spacing:14

            Label{text:"GRAPHICS & VIEW";color:"#00e5ff";font.bold:true;font.pixelSize:13;font.letterSpacing:2;Layout.alignment:Qt.AlignHCenter}
            Rectangle{Layout.fillWidth:true;height:1;color:"#1e1e30"}

            Label{text:"EDITOR MODE";color:"#444";font.pixelSize:10;font.bold:true;font.letterSpacing:1}
            RowLayout {
                spacing:8; Layout.fillWidth:true
                Repeater {
                    model:[{lbl:"🎹  MIDI EDITOR",desc:"Falling notes · piano at bottom",m:0},
                           {lbl:"🥁  BEAT MAKER", desc:"Horizontal lanes · piano at left", m:1}]
                    delegate:Rectangle {
                        Layout.fillWidth:true; height:58; radius:8
                        color:viewMode===modelData.m?"#0a2030":"#141420"
                        border.color:viewMode===modelData.m?"#00e5ff":"#252535"
                        border.width:viewMode===modelData.m?2:1
                        Behavior on color{ColorAnimation{duration:150}}
                        Column{anchors.centerIn:parent;spacing:4
                            Text{text:modelData.lbl;color:viewMode===modelData.m?"#00e5ff":"#777";font.pixelSize:11;font.bold:true;anchors.horizontalCenter:parent.horizontalCenter}
                            Text{text:modelData.desc;color:"#333";font.pixelSize:8;anchors.horizontalCenter:parent.horizontalCenter}}
                        MouseArea{anchors.fill:parent;onClicked:{viewMode=modelData.m;rc()}}
                    }
                }
            }

            Rectangle{Layout.fillWidth:true;height:1;color:"#1e1e30"}
            Label{text:"ZOOM";color:"#444";font.pixelSize:10;font.bold:true;font.letterSpacing:1}

            Repeater {
                model:[{lbl:"Time →",  min:0.02, max:0.7,  prop:"pxPerTick", fmt:function(v){return (v*100).toFixed(0)+"%"}},
                       {lbl:"Row ↕",   min:8,    max:44,   prop:"rowH",      fmt:function(v){return Math.round(v)+"px"}},
                       {lbl:"Lane ↕",  min:18,   max:100,  prop:"laneH",     fmt:function(v){return Math.round(v)+"px"}}]
                delegate:RowLayout {
                    Label{text:modelData.lbl;color:"#aaa";font.pixelSize:11;Layout.preferredWidth:66}
                    Slider {
                        id:zslider; Layout.fillWidth:true
                        from:modelData.min; to:modelData.max
                        value: modelData.prop==="pxPerTick"?root.pxPerTick:modelData.prop==="rowH"?root.rowH:root.laneH
                        onValueChanged:{
                            if(modelData.prop==="pxPerTick") root.pxPerTick=value
                            else if(modelData.prop==="rowH") root.rowH=value
                            else root.laneH=value
                            rc()
                        }
                        background:Rectangle{y:(parent.availableHeight-3)/2;width:parent.availableWidth;height:3;color:"#222";radius:2}
                        handle:Rectangle{x:parent.visualPosition*(parent.availableWidth-10);y:(parent.availableHeight-10)/2;width:10;height:10;radius:5;color:"#00e5ff"}
                    }
                    Text{
                        text:modelData.prop==="pxPerTick"?modelData.fmt(root.pxPerTick):modelData.prop==="rowH"?modelData.fmt(root.rowH):modelData.fmt(root.laneH)
                        color:"#00e5ff";font.pixelSize:10;font.family:"Monospace";width:36
                    }
                }
            }

            Rectangle{Layout.fillWidth:true;height:1;color:"#1e1e30"}
            Label{text:"GRID & TIMING";color:"#444";font.pixelSize:10;font.bold:true;font.letterSpacing:1}
            RowLayout{Label{text:"Total Bars";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}
                SpinBox{from:1;to:256;value:root.totalBars;palette.text:"white";palette.base:"#111";onValueChanged:{root.totalBars=value;rc()}}}
            RowLayout{Label{text:"BPM";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}
                SpinBox{from:20;to:400;value:root.bpm;editable:true;palette.text:"white";palette.base:"#111";onValueChanged:root.bpm=value}}
            RowLayout{Label{text:"Beats / Bar";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}
                SpinBox{from:1;to:16;value:root.beatsPerBar;palette.text:"white";palette.base:"#111";onValueChanged:{root.beatsPerBar=value;rc()}}}

            Rectangle{Layout.fillWidth:true;height:1;color:"#1e1e30"}
            Label{text:"PLAYBACK";color:"#444";font.pixelSize:10;font.bold:true;font.letterSpacing:1}
            RowLayout{Label{text:"Loop";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}Switch{checked:root.loopEnabled;onCheckedChanged:root.loopEnabled=checked}}
            RowLayout{Label{text:"Snap to Grid";color:"#aaa";font.pixelSize:11;Layout.fillWidth:true}Switch{checked:root.snapEnabled;onCheckedChanged:root.snapEnabled=checked}}

            Item{Layout.fillHeight:true}
            Button{text:"Close";Layout.alignment:Qt.AlignRight;onClicked:graphicsPopup.close()}
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // HEADER TOOLBAR — mirrors Main.qml right side exactly
    // ─────────────────────────────────────────────────────────────────────────
    header: ToolBar {
        background:Rectangle{color:"#0e0e18"
            Rectangle{anchors.bottom:parent.bottom;width:parent.width;height:1;color:"#00e5ff18"}}
        RowLayout {
            anchors.fill:parent; anchors.leftMargin:10; anchors.rightMargin:10; spacing:4

            Text{text:"LEPP";color:"#00e5ff";font.bold:true;font.pixelSize:15;font.letterSpacing:3}
            Text{text:"MIDI";color:"#00e5ff55";font.bold:true;font.pixelSize:11;font.letterSpacing:4}
            Rectangle{width:1;height:26;color:"#1e1e30"}

            // Transport
            Repeater {
                model:[{ic:"⏮",tip:"Rewind",       a:"rew"},
                       {ic:"▶", tip:"Play (Space)",  a:"play"},
                       {ic:"⏹",tip:"Stop",          a:"stop"},
                       {ic:"⏺",tip:"Record (R)",    a:"rec"},
                       {ic:"🔁",tip:"Loop",          a:"loop"}]
                delegate:ToolButton {
                    text:modelData.a==="play"?(isPlaying?"⏸":"▶"):modelData.ic
                    font.pixelSize:15
                    palette.buttonText:{
                        if(modelData.a==="play") return isPlaying?"#ffcc00":"#00e5ff"
                        if(modelData.a==="rec")  return isRecording?"#ff3333":"#555"
                        if(modelData.a==="loop") return loopEnabled?"#00e5ff":"#444"
                        return "#888"
                    }
                    ToolTip.visible:hovered;ToolTip.text:modelData.tip
                    onClicked:{
                        if(modelData.a==="rew")  stop()
                        else if(modelData.a==="play") isPlaying?pause():play()
                        else if(modelData.a==="stop") stop()
                        else if(modelData.a==="rec")  isRecording=!isRecording
                        else if(modelData.a==="loop") loopEnabled=!loopEnabled
                    }
                    background:Rectangle{color:(modelData.a==="play"&&isPlaying)||(modelData.a==="rec"&&isRecording)||(modelData.a==="loop"&&loopEnabled)?"#0a1e28":"transparent";radius:4}
                }
            }

            Rectangle{width:1;height:26;color:"#1e1e30"}

            Text{text:"BPM";color:"#444";font.pixelSize:9;font.family:"Monospace"}
            SpinBox{from:20;to:400;value:bpm;editable:true;implicitWidth:76;palette.text:"white";palette.base:"#111";onValueChanged:bpm=value}

            Rectangle{width:1;height:26;color:"#1e1e30"}

            Text{text:"GRID";color:"#444";font.pixelSize:9;font.family:"Monospace"}
            ComboBox{
                id:subdivCombo
                model:["1/1","1/2","1/3","1/4","1/6","1/8","1/12","1/16","1/32"]
                currentIndex:3;implicitWidth:76;palette.text:"white";palette.base:"#0e0e18"
                property var vals:[1,2,3,4,6,8,12,16,32]
                onCurrentIndexChanged:{subdivision=vals[currentIndex];rc()}
                contentItem:Text{text:subdivCombo.displayText;color:"#00e5ff";font.pixelSize:12;verticalAlignment:Text.AlignVCenter;leftPadding:8}
            }
            ToolButton{text:"🧲";font.pixelSize:13;palette.buttonText:snapEnabled?"#00e5ff":"#333";ToolTip.visible:hovered;ToolTip.text:"Snap to Grid";onClicked:snapEnabled=!snapEnabled;background:Rectangle{color:snapEnabled?"#0a1e28":"transparent";radius:4}}

            Rectangle{width:1;height:26;color:"#1e1e30"}

            // Tool palette
            Repeater {
                model:[{ic:"✏",  t:"draw",     tip:"Draw (D)"},
                       {ic:"↗",  t:"line",      tip:"Line (L)  drag to fill straight run of notes"},
                       {ic:"∿",  t:"curve",     tip:"Curve (C)  freehand → notes follow your path"},
                       {ic:"▭",  t:"select",    tip:"Select (S)  rubber-band · Shift adds"},
                       {ic:"🗑", t:"erase",     tip:"Erase (E)"},
                       {ic:"↕",  t:"velocity",  tip:"Velocity (V)  drag note to set level"}]
                delegate:ToolButton{
                    text:modelData.ic;font.pixelSize:13
                    palette.buttonText:activeTool===modelData.t?"#00e5ff":"#555"
                    ToolTip.visible:hovered;ToolTip.text:modelData.tip
                    onClicked:activeTool=modelData.t
                    background:Rectangle{color:activeTool===modelData.t?"#0a1e28":"transparent";radius:4;border.color:activeTool===modelData.t?"#00e5ff33":"transparent";border.width:1}
                }
            }

            Rectangle{width:1;height:26;color:"#1e1e30"}

            Text{text:"VEL";color:"#444";font.pixelSize:9;font.family:"Monospace"}
            Slider{
                from:1;to:127;value:drawVelocity;implicitWidth:76;implicitHeight:24
                onValueChanged:drawVelocity=Math.round(value)
                handle:Rectangle{x:parent.visualPosition*(parent.availableWidth-9);y:(parent.availableHeight-9)/2;width:9;height:9;radius:5;color:"#00e5ff"}
                background:Rectangle{y:(parent.availableHeight-3)/2;width:parent.availableWidth;height:3;color:"#222";radius:2
                    Rectangle{width:parent.parent.visualPosition*parent.width;height:3;color:"#00e5ff44";radius:2}}
            }
            Text{text:drawVelocity;color:"#00e5ff";font.pixelSize:10;font.family:"Monospace";width:24}

            Rectangle{width:1;height:26;color:"#1e1e30"}

            // Edit actions
            Repeater{
                model:[{ic:"⧉",tip:"All Ctrl+A",   a:"all"},
                       {ic:"✂",tip:"Cut Ctrl+X",    a:"cut"},
                       {ic:"⎘",tip:"Copy Ctrl+C",   a:"copy"},
                       {ic:"⎗",tip:"Paste Ctrl+V",  a:"paste"},
                       {ic:"⊕",tip:"Duplicate",     a:"dup"},
                       {ic:"⌫",tip:"Delete Del",    a:"del"},
                       {ic:"⊡",tip:"Quantize Q",    a:"quant"},
                       {ic:"⤓",tip:"Mute M",        a:"mute"},
                       {ic:"⇄",tip:"Reverse Ctrl+R",a:"rev"}]
                delegate:ToolButton{
                    text:modelData.ic;font.pixelSize:12;palette.buttonText:"#666"
                    ToolTip.visible:hovered;ToolTip.text:modelData.tip
                    onClicked:{
                        var a=modelData.a
                        if(a==="all")   selectAll()
                        else if(a==="cut")   cutSelected()
                        else if(a==="copy")  copySelected()
                        else if(a==="paste") initiatePaste()
                        else if(a==="dup")   duplicateSelected()
                        else if(a==="del")   deleteSelected()
                        else if(a==="quant") quantizeSelected()
                        else if(a==="mute")  muteToggle()
                        else if(a==="rev")   reverseSelected()
                    }
                }
            }

            Rectangle{width:1;height:26;color:"#1e1e30"}

            // Position + note count
            Text{
                color:"#ffcc00";font.pixelSize:12;font.family:"Monospace"
                text:{
                    var t=playheadTick,tpb=pPQ,bpb=beatsPerBar
                    var bar=Math.floor(t/(tpb*bpb))+1
                    var beat=Math.floor((t%(tpb*bpb))/tpb)+1
                    var sub=Math.floor((t%tpb)/(tpb/Math.max(1,subdivision)))+1
                    return (""+bar).padStart(3,'0')+":"+beat+":"+sub
                }
            }
            Text{text:notes.length+" notes";color:"#2a2a50";font.pixelSize:9;font.family:"Monospace"}

            // Paste anchor blink indicator
            Text{
                visible:awaitingPasteAnchor
                text:"⌖ CLICK TO PASTE"; color:"#ff9900"
                font.pixelSize:11;font.bold:true;font.family:"Monospace"
                SequentialAnimation on opacity{loops:Animation.Infinite
                    NumberAnimation{to:0.2;duration:450}NumberAnimation{to:1;duration:450}}
            }

            Item{Layout.fillWidth:true}

            // Mirror Main.qml right-side buttons exactly
            Button{text:"⚙ Graphics";onClicked:graphicsPopup.open()}
            Button{text:"Settings";   onClicked:if(backend)backend.showSettings()}
            Button{text:"📊 Observe Load";onClicked:loadMonitorPopup.open()}
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // MAIN BODY
    // ─────────────────────────────────────────────────────────────────────────
    ColumnLayout {
        anchors.fill:parent; spacing:0

        // ── MINIMAP ───────────────────────────────────────────────────────────
        Item {
            Layout.fillWidth:true; height:30
            Rectangle{anchors.fill:parent;color:"#08080e"}
            Rectangle{anchors.bottom:parent.bottom;width:parent.width;height:1;color:"#1a1a30"}

            Canvas {
                id: miniMapCanvas
                anchors.fill:parent; anchors.margins:2
                onPaint: {
                    var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                    ctx.fillStyle="#0c0c16"; ctx.fillRect(0,0,width,height)
                    var total=totalTicks; if(!total) return
                    notes.forEach(function(n){
                        var x=(n.tick/total)*width
                        var y=(1-(n.pitch-mIDI_LO)/n_ROWS)*(height-4)+2
                        ctx.fillStyle=n.muted?"#222":n.selected?"#ffcc00":"#00e5ff88"
                        ctx.fillRect(x,y,Math.max(1,(n.dur/total)*width),1.5)
                    })
                    // viewport box
                    var af=viewMode===0?gridFlickH:gridFlickB
                    var tp=total*pxPerTick
                    var vl=(af.contentX/tp)*width, vw=(af.width/tp)*width
                    ctx.fillStyle="rgba(0,229,255,0.05)"; ctx.fillRect(vl,0,vw,height)
                    ctx.strokeStyle="#00e5ff33"; ctx.lineWidth=1; ctx.strokeRect(vl,0,vw,height)
                    // playhead
                    var ph=(playheadTick/total)*width
                    ctx.strokeStyle="#ffcc00"; ctx.lineWidth=1.5
                    ctx.beginPath();ctx.moveTo(ph,0);ctx.lineTo(ph,height);ctx.stroke()
                }
                MouseArea {
                    anchors.fill:parent
                    function seek(mx){
                        var r=Math.max(0,Math.min(1,mx/parent.width))
                        playheadTick=r*totalTicks
                        var px=playheadTick*pxPerTick
                        if(viewMode===0) gridFlickH.contentX=Math.max(0,px-gridFlickH.width/2)
                        else             gridFlickB.contentX=Math.max(0,px-gridFlickB.width/2)
                        rc()
                    }
                    onPressed:(m)=>seek(m.x)
                    onPositionChanged:(m)=>{if(m.buttons)seek(m.x)}
                }
            }
            Connections{target:gridFlickH;function onContentXChanged(){miniMapCanvas.requestPaint()}}
            Connections{target:gridFlickB;function onContentXChanged(){miniMapCanvas.requestPaint()}}
        }

        // ═════════════════════════════════════════════════════════════════════
        // MIDI EDITOR VIEW  (viewMode === 0)
        // Piano keyboard horizontal at BOTTOM, grid grows upward
        // ═════════════════════════════════════════════════════════════════════
        Item {
            id: midiView
            Layout.fillWidth:true; Layout.fillHeight:true
            visible: viewMode===0

            // ── Scrollable grid ───────────────────────────────────────────────
            Flickable {
                id: gridFlickH
                anchors.left:parent.left; anchors.right:parent.right
                anchors.top:parent.top; anchors.bottom:velLaneRect.top
                contentWidth:  Math.max(width+10, totalTicks*pxPerTick+100)
                contentHeight: Math.max(height+10, n_ROWS*rowH+40)
                clip:true; boundsBehavior:Flickable.StopAtBounds
                ScrollBar.horizontal:ScrollBar{policy:ScrollBar.AsNeeded;palette.mid:"#00e5ff"}
                ScrollBar.vertical:  ScrollBar{policy:ScrollBar.AsNeeded;palette.mid:"#00e5ff"}
                onContentXChanged:{miniMapCanvas.requestPaint();velCanvas.requestPaint()}

                // Grid background
                Canvas {
                    id: gridBgH
                    width:  Math.max(gridFlickH.contentWidth,  gridFlickH.width)
                    height: Math.max(gridFlickH.contentHeight, gridFlickH.height)
                    Connections{target:root
                        function onPxPerTickChanged()  {gridBgH.requestPaint()}
                        function onRowHChanged()        {gridBgH.requestPaint()}
                        function onTotalBarsChanged()   {gridBgH.requestPaint()}
                        function onSubdivisionChanged() {gridBgH.requestPaint()}
                        function onBeatsPerBarChanged() {gridBgH.requestPaint()}
                        function onCellTicksChanged()   {gridBgH.requestPaint()}
                        function onTotalTicksChanged()  {gridBgH.requestPaint()}}
                    onPaint: {
                        var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                        var ppt=pxPerTick, rh=rowH, W=width
                        for(var r=0;r<n_ROWS;r++){
                            var p=rowToPitch(r)
                            var y=(n_ROWS-1-r)*rh
                            ctx.fillStyle=isBlack(p)?"#0e0e18":"#131320"
                            ctx.fillRect(0,y,W,rh)
                            if(p%12===0){ctx.strokeStyle="#1e1e38";ctx.lineWidth=1;ctx.beginPath();ctx.moveTo(0,y);ctx.lineTo(W,y);ctx.stroke()}
                        }
                        var cell=pPQ/subdivision, tot=totalBars*beatsPerBar*pPQ
                        for(var t=0;t<=tot;t+=cell){
                            var x=t*ppt
                            var isBar=(t%(pPQ*beatsPerBar)===0), isBeat=(t%pPQ===0)
                            ctx.strokeStyle=isBar?"#252548":isBeat?"#181835":"#111125"
                            ctx.lineWidth=isBar?1.5:0.5
                            ctx.beginPath();ctx.moveTo(x,0);ctx.lineTo(x,n_ROWS*rh);ctx.stroke()
                        }
                        ctx.fillStyle="#22224a"; ctx.font="9px Monospace"
                        for(var b=0;b<totalBars;b++){var bx=b*beatsPerBar*pPQ*ppt;ctx.fillText(b+1,bx+3,10)}
                    }
                }

                // Notes + playhead + selection + stroke preview
                Canvas {
                    id: pianoRollCanvas
                    anchors.fill:gridBgH; width:gridBgH.width; height:gridBgH.height
                    property real sx1:0; property real sy1:0; property real sx2:0; property real sy2:0
                    property bool selDrag:false
                    property var  strokePts:[]; property bool strokeDrag:false

                    onPaint: {
                        var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                        var ppt=pxPerTick, rh=rowH

                        notes.forEach(function(n){
                            var x=n.tick*ppt, y=(n_ROWS-1-pitchToRow(n.pitch))*rh
                            var w=Math.max(2,n.dur*ppt-1), h=rh-1
                            var snd=_sounding.indexOf(n.id)!==-1
                            var col=n.muted?"#222":n.selected?"#ffcc00":snd?"#ff5522":isBlack(n.pitch)?"#00a8c0":"#00d4f0"
                            ctx.fillStyle=col
                            ctx.beginPath()
                            if(ctx.roundRect){
                                ctx.roundRect(x,y+1,w,h-1,2)
                            } else {
                                ctx.rect(x,y+1,w,h-1)
                            }
                            ctx.fill()
                            ctx.fillStyle="rgba(0,0,0,"+(0.55-n.vel/127*0.5)+")"
                            ctx.fillRect(x,y+1,w,h-1)
                            ctx.fillStyle="rgba(255,255,255,0.18)"; ctx.fillRect(x+1,y+2,w-2,2)
                            if(w>10){ctx.fillStyle="rgba(255,255,255,0.45)";ctx.fillRect(x+w-4,y+3,3,h-6)}
                            if(n.muted&&rh>10){ctx.fillStyle="#777";ctx.font="7px Monospace";ctx.fillText("M",x+2,y+rh-3)}
                        })

                        if(selDrag){
                            var rx=Math.min(sx1,sx2),ry=Math.min(sy1,sy2),rw=Math.abs(sx2-sx1),rh2=Math.abs(sy2-sy1)
                            ctx.fillStyle="rgba(0,180,255,0.05)";ctx.fillRect(rx,ry,rw,rh2)
                            ctx.strokeStyle="#00c8ff";ctx.lineWidth=1;ctx.setLineDash([5,3]);ctx.strokeRect(rx,ry,rw,rh2);ctx.setLineDash([])
                        }

                        if(strokeDrag&&strokePts.length>1){
                            ctx.strokeStyle="rgba(255,200,0,0.55)";ctx.lineWidth=1.5;ctx.setLineDash([4,4])
                            ctx.beginPath();ctx.moveTo(strokePts[0].x,strokePts[0].y)
                            for(var i=1;i<strokePts.length;i++)ctx.lineTo(strokePts[i].x,strokePts[i].y)
                            ctx.stroke();ctx.setLineDash([])
                        }

                        var ph=playheadTick*ppt
                        ctx.strokeStyle="#ffcc00";ctx.lineWidth=1.5
                        ctx.beginPath();ctx.moveTo(ph,0);ctx.lineTo(ph,height);ctx.stroke()
                        ctx.fillStyle="#ffcc00"
                        ctx.beginPath();ctx.moveTo(ph-5,0);ctx.lineTo(ph+5,0);ctx.lineTo(ph,8);ctx.closePath();ctx.fill()
                    }
                }

                // Grid mouse area
                MouseArea {
                    id: gridMouseH
                    anchors.fill:pianoRollCanvas
                    acceptedButtons:Qt.LeftButton|Qt.RightButton
                    hoverEnabled:true

                    property bool nd:false
                    property bool nr:false
                    property  bool bs:false
                    property int hid:-1; property real dto:0; property int dro:0
                    property real rsd:0; property real rsx:0

                    function tickAt(x){return x/pxPerTick}
                    function rowAt(y){return n_ROWS-1-Math.floor(y/rowH)}
                    function pitchAt(y){return rowToPitch(rowAt(y))}
                    function noteAt(x,y){
                        var t=tickAt(x),p=pitchAt(y)
                        for(var i=notes.length-1;i>=0;i--){var n=notes[i];if(n.pitch===p&&t>=n.tick&&t<n.tick+n.dur)return n}
                        return null
                    }
                    function onRE(x,n){var ex=(n.tick+n.dur)*pxPerTick;return x>=ex-7&&x<=ex+3}

                    onPressed:(m)=>{
                        gridFlickH.interactive=false
                        var x=m.x,y=m.y
                        if(awaitingPasteAnchor){_doPaste(snap(tickAt(x)),pitchAt(y));gridFlickH.interactive=true;return}
                        if(m.button===Qt.RightButton){var rh=noteAt(x,y);if(rh)removeById(rh.id);gridFlickH.interactive=true;return}
                        var hit=noteAt(x,y)
                        if(activeTool==="draw"){
                            if(hit){if(onRE(x,hit)){nr=true;hid=hit.id;rsx=x;rsd=hit.dur}
                                    else{if(!hit.selected)clearSel();nd=true;hid=hit.id;dto=tickAt(x)-hit.tick;dro=rowAt(y)-pitchToRow(hit.pitch);
                                         notes=notes.map(function(n){if(n.id===hit.id)n.selected=true;return n});selectedIds=[hit.id];pianoRollCanvas.requestPaint()}}
                            else addNote(pitchAt(y),tickAt(x),cellTicks,drawVelocity)
                        } else if(activeTool==="select"){
                            if(hit){if(!(m.modifiers&Qt.ShiftModifier))clearSel();
                                    notes=notes.map(function(n){if(n.id===hit.id)n.selected=!n.selected;return n});
                                    selectedIds=notes.filter(function(n){return n.selected}).map(function(n){return n.id});pianoRollCanvas.requestPaint()}
                            else{if(!(m.modifiers&Qt.ShiftModifier))clearSel();bs=true;
                                 pianoRollCanvas.sx1=x;pianoRollCanvas.sy1=y;pianoRollCanvas.sx2=x;pianoRollCanvas.sy2=y;pianoRollCanvas.selDrag=true}
                        } else if(activeTool==="erase"){if(hit)removeById(hit.id)
                        } else if(activeTool==="velocity"){
                            if(hit){var rt=(n_ROWS-1-pitchToRow(hit.pitch))*rowH;var nv=Math.max(1,Math.min(127,Math.round((1.0-(y-rt)/rowH)*127)));notes=notes.map(function(n){if(n.id===hit.id)n.vel=nv;return n});rc()}
                        } else if(activeTool==="line"||activeTool==="curve"){
                            pianoRollCanvas.strokePts=[{x:x,y:y}];pianoRollCanvas.strokeDrag=true
                        }
                    }

                    onPositionChanged:(m)=>{
                        var x=m.x,y=m.y
                        if(nd&&hid>=0){
                            var tg=Math.max(0,snap(tickAt(x)-dto));var rg=Math.max(0,Math.min(n_ROWS-1,rowAt(y)-dro))
                            notes=notes.map(function(n){if(n.id===hid){n.tick=tg;n.pitch=rowToPitch(rg)};return n});pianoRollCanvas.requestPaint();velCanvas.requestPaint()
                        } else if(nr&&hid>=0){
                            var nd2=Math.max(cellTicks/8,snap(rsd+(x-rsx)/pxPerTick));notes=notes.map(function(n){if(n.id===hid)n.dur=nd2;return n});pianoRollCanvas.requestPaint()
                        } else if(bs){pianoRollCanvas.sx2=x;pianoRollCanvas.sy2=y;pianoRollCanvas.requestPaint()
                        } else if(activeTool==="erase"&&(m.buttons&Qt.LeftButton)){var h2=noteAt(x,y);if(h2)removeById(h2.id)
                        } else if((activeTool==="line"||activeTool==="curve")&&pianoRollCanvas.strokeDrag){
                            var pts=pianoRollCanvas.strokePts.slice();pts.push({x:x,y:y});pianoRollCanvas.strokePts=pts;pianoRollCanvas.requestPaint()
                        }
                        var hn=noteAt(x,y)
                        if(hn&&activeTool==="draw") cursorShape=onRE(x,hn)?Qt.SizeHorCursor:Qt.SizeAllCursor
                        else if(activeTool==="erase") cursorShape=Qt.ForbiddenCursor
                        else cursorShape=Qt.CrossCursor
                    }

                    onReleased:(m)=>{
                        gridFlickH.interactive=true
                        if(bs){
                            var x1=Math.min(pianoRollCanvas.sx1,pianoRollCanvas.sx2),y1=Math.min(pianoRollCanvas.sy1,pianoRollCanvas.sy2)
                            var x2=Math.max(pianoRollCanvas.sx1,pianoRollCanvas.sx2),y2=Math.max(pianoRollCanvas.sy1,pianoRollCanvas.sy2)
                            notes=notes.map(function(n){if(n.tick>=tickAt(x1)&&n.tick+n.dur<=tickAt(x2)&&n.pitch>=pitchAt(y2)&&n.pitch<=pitchAt(y1))n.selected=true;return n})
                            selectedIds=notes.filter(function(n){return n.selected}).map(function(n){return n.id})
                            pianoRollCanvas.selDrag=false;pianoRollCanvas.requestPaint()
                        }
                        if((activeTool==="line"||activeTool==="curve")&&pianoRollCanvas.strokeDrag){
                            strokeToNotes(pianoRollCanvas.strokePts,activeTool==="curve")
                            pianoRollCanvas.strokePts=[];pianoRollCanvas.strokeDrag=false;pianoRollCanvas.requestPaint()
                        }
                        nd=false;nr=false;bs=false;hid=-1
                    }

                    onWheel:(w)=>{
                        if(w.modifiers&Qt.ControlModifier){pxPerTick=Math.max(0.02,Math.min(0.8,pxPerTick*(w.angleDelta.y>0?1.12:0.89)));rc()}
                        else if(w.modifiers&Qt.ShiftModifier){rowH=Math.max(6,Math.min(48,rowH*(w.angleDelta.y>0?1.1:0.91)));rc()}
                        else gridFlickH.contentX=Math.max(0,gridFlickH.contentX-w.angleDelta.y*0.5)
                    }
                }
            }

            // ── Velocity lane ─────────────────────────────────────────────────
            Rectangle {
                id: velLaneRect
                anchors.left:parent.left; anchors.right:parent.right; anchors.bottom:bottomPianoRect.top
                height:62; color:"#07070d"
                border.color:"#0e0e22"; border.width:1; z:4

                Text{anchors.left:parent.left;anchors.top:parent.top;anchors.margins:3
                     text:"VELOCITY";color:"#1a1a40";font.pixelSize:8;font.family:"Monospace";font.letterSpacing:2}

                Canvas {
                    id: velCanvas
                    anchors.fill:parent; anchors.topMargin:12
                    onPaint:{
                        var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                        var scrollX=gridFlickH.contentX, ppt=pxPerTick, h=height
                        ctx.strokeStyle="#111128";ctx.lineWidth=0.5;ctx.beginPath();ctx.moveTo(0,h*0.5);ctx.lineTo(width,h*0.5);ctx.stroke()
                        notes.forEach(function(n){
                            var x=n.tick*ppt-scrollX; if(x<-4||x>width+4) return
                            var bh=(n.vel/127)*(h-2)
                            var snd=_sounding.indexOf(n.id)!==-1
                            ctx.fillStyle=n.selected?"#ffcc00":snd?"#ff5522":n.muted?"#222":"#00d0c0"
                            ctx.fillRect(x,h-bh,Math.max(2,n.dur*ppt-1),bh)
                        })
                        var ph=playheadTick*ppt-scrollX
                        ctx.strokeStyle="#ffcc0044";ctx.lineWidth=1;ctx.beginPath();ctx.moveTo(ph,0);ctx.lineTo(ph,h);ctx.stroke()
                    }
                    MouseArea{
                        anchors.fill:parent
                        function adj(m){
                            var scrollX=gridFlickH.contentX, tick=(m.x+scrollX)/pxPerTick
                            var best=null,bestD=999999
                            notes.forEach(function(n){var d=Math.abs(n.tick-tick);if(d<bestD){bestD=d;best=n}})
                            if(best&&bestD<cellTicks){
                                var nv=Math.max(1,Math.min(127,Math.round((1.0-m.y/parent.height)*127)))
                                notes=notes.map(function(n){if(n.id===best.id)n.vel=nv;return n});velCanvas.requestPaint()
                            }
                        }
                        onPressed:(m)=>adj(m); onPositionChanged:(m)=>{if(m.buttons)adj(m)}
                    }
                }
                Connections{target:gridFlickH;function onContentXChanged(){velCanvas.requestPaint()}}
            }

            // ── Bottom piano keyboard ─────────────────────────────────────────
            // Scrolls in sync with horizontal grid, shows all 88 keys
            Rectangle {
                id: bottomPianoRect
                anchors.left:parent.left; anchors.right:parent.right; anchors.bottom:parent.bottom
                height:pianoKeyH; color:"#0a0a14"; clip:true; z:5
                Rectangle{anchors.top:parent.top;width:parent.width;height:1;color:"#00e5ff1a"}

                Flickable {
                    id: bottomPianoFlick
                    anchors.fill:parent
                    contentWidth:Math.max(width, n_ROWS*_kw()+20)
                    interactive:false; clip:true

                    function _kw(){
                        return Math.max(6, (totalTicks*pxPerTick) / n_ROWS)
                    }

                    Connections{target:gridFlickH;function onContentXChanged(){bottomPianoFlick.contentX=gridFlickH.contentX}}
                    Connections{target:root
                        function onPxPerTickChanged(){bottomPianoCanvas.requestPaint()}
                        function onTotalTicksChanged(){bottomPianoCanvas.requestPaint()}
                    }

                    Canvas {
                        id: bottomPianoCanvas
                        width:Math.max(bottomPianoFlick.contentWidth, bottomPianoFlick.width)
                        height:bottomPianoFlick.height

                        onPaint:{
                            var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                            var kw=bottomPianoFlick._kw()
                            for(var r=0;r<n_ROWS;r++){
                                var p=rowToPitch(r)
                                var blk=isBlack(p)
                                var snd=_sounding.some(function(id){var n=notes.find(function(x){return x.id===id});return n&&n.pitch===p})
                                var kx=r*kw, kh=blk?height*0.62:height-1
                                ctx.fillStyle=snd?"#00e5ff":blk?"#181820":"#d8d8e4"
                                ctx.fillRect(kx,0,kw,kh)
                                ctx.strokeStyle="#080810";ctx.lineWidth=0.5;ctx.strokeRect(kx,0,kw,kh)
                                if(p%12===0||snd){
                                    ctx.fillStyle=snd?"#080810":"#666"
                                    ctx.font="bold "+Math.max(7,kw*0.55)+"px Monospace"
                                    ctx.fillText(noteLabel(p),kx+2,height-5)
                                }
                            }
                        }
                        Connections{target:root;function on_soundingChanged(){bottomPianoCanvas.requestPaint()}}
                    }

                    MouseArea{
                        anchors.fill:parent
                        onPressed:(m)=>{
                            var kw=bottomPianoFlick._kw()
                            var r=Math.floor((m.x+bottomPianoFlick.contentX)/kw)
                            if(r>=0&&r<n_ROWS) previewPitch(rowToPitch(r))
                        }
                    }
                }
            }
        }

        // ═════════════════════════════════════════════════════════════════════
        // BEAT MAKER VIEW  (viewMode === 1)
        // Horizontal lanes, time→right, vertical piano at LEFT
        // ═════════════════════════════════════════════════════════════════════
        Item {
            id: beatView
            Layout.fillWidth:true; Layout.fillHeight:true
            visible: viewMode===1

            // ── Left piano ────────────────────────────────────────────────────
            Rectangle {
                id: leftPianoRect
                anchors.left:parent.left; anchors.top:parent.top; anchors.bottom:parent.bottom
                width:pianoKeyW; color:"#0a0a14"; clip:true; z:5
                Rectangle{anchors.right:parent.right;height:parent.height;width:1;color:"#00e5ff1a"}

                Canvas {
                    id: leftPianoCanvas
                    anchors.fill:parent
                    onPaint:{
                        var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                        var lh=laneH, scrollY=gridFlickB.contentY
                        for(var r=n_ROWS-1;r>=0;r--){
                            var p=rowToPitch(r)
                            var y=(n_ROWS-1-r)*lh-scrollY
                            if(y+lh<0||y>height) continue
                            var blk=isBlack(p)
                            var snd=_sounding.some(function(id){var n=notes.find(function(x){return x.id===id});return n&&n.pitch===p})
                            ctx.fillStyle=snd?"#00e5ff":blk?"#141420":"#1e1e2c"
                            ctx.fillRect(0,y,width-1,lh-1)
                            ctx.strokeStyle="#0a0a18";ctx.lineWidth=0.5;ctx.strokeRect(0,y,width,lh)
                            if(blk&&!snd){ctx.fillStyle="#00e5ff1a";ctx.fillRect(width-5,y+1,4,lh-2)}
                            ctx.fillStyle=snd?"#0a0a14":blk?"#888":"#ccc"
                            ctx.font="bold "+Math.min(11,lh*0.5)+"px Monospace"
                            ctx.fillText(noteLabel(p),4,y+lh*0.65)
                        }
                    }
                    Connections{target:gridFlickB;function onContentYChanged(){leftPianoCanvas.requestPaint()}}
                    Connections{target:root
                        function onLaneHChanged(){leftPianoCanvas.requestPaint()}
                        function on_soundingChanged(){leftPianoCanvas.requestPaint()}}
                }
                MouseArea{anchors.fill:parent;onPressed:(m)=>{
                    var scrollY=gridFlickB.contentY,r=n_ROWS-1-Math.floor((m.y+scrollY)/laneH)
                    if(r>=0&&r<n_ROWS)previewPitch(rowToPitch(r))
                }}
            }

            // ── Time ruler ────────────────────────────────────────────────────
            Rectangle {
                id: beatRulerRect
                anchors.left:leftPianoRect.right; anchors.right:parent.right; anchors.top:parent.top
                height:26; color:"#0b0b18"; clip:true; z:4
                Rectangle{anchors.bottom:parent.bottom;width:parent.width;height:1;color:"#1a1a38"}

                Canvas {
                    id: beatRulerCanvas
                    anchors.fill:parent
                    Connections{target:gridFlickB;function onContentXChanged(){beatRulerCanvas.requestPaint()}}
                    Connections{target:root
                        function onPxPerTickChanged(){beatRulerCanvas.requestPaint()}
                        function onSubdivisionChanged(){beatRulerCanvas.requestPaint()}
                        function onTotalBarsChanged(){beatRulerCanvas.requestPaint()}}
                    onPaint:{
                        var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                        ctx.fillStyle="#0b0b18"; ctx.fillRect(0,0,width,height)
                        var ppt=pxPerTick,tpb=pPQ,bpb=beatsPerBar,bars=totalBars,scrollX=gridFlickB.contentX,tot=bars*bpb*tpb
                        for(var t=0;t<=tot;t+=tpb/subdivision){
                            var x=t*ppt-scrollX; if(x<0||x>width) continue
                            var isBar=(t%(tpb*bpb)===0),isBeat=(t%tpb===0)
                            ctx.strokeStyle=isBar?"#303068":isBeat?"#202050":"#161635"
                            ctx.lineWidth=isBar?1.5:0.5;ctx.beginPath();ctx.moveTo(x,0);ctx.lineTo(x,height);ctx.stroke()
                            if(isBar){ctx.fillStyle="#5050a8";ctx.font="9px Monospace";ctx.fillText(""+(t/(tpb*bpb)+1),x+3,height-4)}
                            else if(isBeat&&pxPerTick>0.05){ctx.fillStyle="#303060";ctx.font="7px Monospace";ctx.fillText("."+Math.floor((t%(tpb*bpb))/tpb+1),x+2,height-3)}
                        }
                        var ph=playheadTick*ppt-scrollX
                        ctx.strokeStyle="#ffcc00";ctx.lineWidth=1.5;ctx.beginPath();ctx.moveTo(ph,0);ctx.lineTo(ph,height);ctx.stroke()
                        ctx.fillStyle="#ffcc00";ctx.beginPath();ctx.moveTo(ph-4,0);ctx.lineTo(ph+4,0);ctx.lineTo(ph,7);ctx.closePath();ctx.fill()
                    }
                }
            }

            // ── Beat scrollable grid ──────────────────────────────────────────
            Flickable {
                id: gridFlickB
                anchors.left:leftPianoRect.right; anchors.right:parent.right
                anchors.top:beatRulerRect.bottom; anchors.bottom:parent.bottom
                contentWidth:  Math.max(width+10, totalTicks*pxPerTick+80)
                contentHeight: Math.max(height+10, n_ROWS*laneH+40)
                clip:true; boundsBehavior:Flickable.StopAtBounds
                ScrollBar.horizontal:ScrollBar{policy:ScrollBar.AsNeeded;palette.mid:"#00e5ff"}
                ScrollBar.vertical:  ScrollBar{policy:ScrollBar.AsNeeded;palette.mid:"#00e5ff"}
                onContentXChanged:{beatRulerCanvas.requestPaint();miniMapCanvas.requestPaint()}
                onContentYChanged:leftPianoCanvas.requestPaint()

                Canvas {
                    id: beatBgCanvas
                    width:  Math.max(gridFlickB.contentWidth,  gridFlickB.width)
                    height: Math.max(gridFlickB.contentHeight, gridFlickB.height)
                    Connections{target:root
                        function onPxPerTickChanged(){beatBgCanvas.requestPaint()}
                        function onLaneHChanged(){beatBgCanvas.requestPaint()}
                        function onTotalBarsChanged(){beatBgCanvas.requestPaint()}
                        function onSubdivisionChanged(){beatBgCanvas.requestPaint()}
                        function onBeatsPerBarChanged(){beatBgCanvas.requestPaint()}
                        function onTotalTicksChanged(){beatBgCanvas.requestPaint()}}
                    onPaint:{
                        var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                        var ppt=pxPerTick,lh=laneH,W=width
                        for(var r=0;r<n_ROWS;r++){
                            var p=rowToPitch(r),y=(n_ROWS-1-r)*lh
                            ctx.fillStyle=isBlack(p)?"#0c0c18":"#10101e"
                            ctx.fillRect(0,y,W,lh)
                            ctx.strokeStyle="#0e0e20";ctx.lineWidth=0.5
                            ctx.beginPath();ctx.moveTo(0,y+lh);ctx.lineTo(W,y+lh);ctx.stroke()
                        }
                        var cell=pPQ/subdivision,tot=totalBars*beatsPerBar*pPQ
                        for(var t=0;t<=tot;t+=cell){
                            var x=t*ppt
                            var isBar=(t%(pPQ*beatsPerBar)===0),isBeat=(t%pPQ===0)
                            ctx.strokeStyle=isBar?"#202045":isBeat?"#161635":"#101025"
                            ctx.lineWidth=isBar?1.5:0.5;ctx.beginPath();ctx.moveTo(x,0);ctx.lineTo(x,n_ROWS*lh);ctx.stroke()
                        }
                    }
                }

                Canvas {
                    id: beatCanvas
                    anchors.fill:beatBgCanvas; width:beatBgCanvas.width; height:beatBgCanvas.height
                    property real bx1:0;property real by1:0;property real bx2:0;property real by2:0;property bool bdrag:false

                    onPaint:{
                        var ctx=getContext("2d"); ctx.clearRect(0,0,width,height)
                        var ppt=pxPerTick,lh=laneH
                        notes.forEach(function(n){
                            var x=n.tick*ppt,y=(n_ROWS-1-pitchToRow(n.pitch))*lh
                            var w=Math.max(4,n.dur*ppt-2),h=lh-2
                            var snd=_sounding.indexOf(n.id)!==-1
                            var col=n.muted?"#1e1e1e":n.selected?"#ffcc00":snd?"#ff5522":"#00d4f0"
                            ctx.fillStyle=col;ctx.beginPath();
                            if(ctx.roundRect){
                                ctx.roundRect(x+1,y+1,w,h,3)
                            } else {
                                ctx.rect(x+1,y+1,w,h);
                            }
                            ctx.fill()
                            ctx.fillStyle="rgba(0,0,0,"+(0.55-n.vel/127*0.5)+")";ctx.fillRect(x+1,y+1,w,h)
                            ctx.fillStyle="rgba(255,255,255,0.18)";ctx.fillRect(x+2,y+2,w-4,2)
                            if(w>12){ctx.fillStyle="rgba(255,255,255,0.4)";ctx.fillRect(x+w-5,y+4,3,h-8)}
                            if(n.muted&&lh>16){ctx.fillStyle="#555";ctx.font="7px Monospace";ctx.fillText("M",x+3,y+lh-4)}
                        })
                        if(bdrag){
                            var rx=Math.min(bx1,bx2),ry=Math.min(by1,by2),rw=Math.abs(bx2-bx1),rh=Math.abs(by2-by1)
                            ctx.fillStyle="rgba(0,180,255,0.05)";ctx.fillRect(rx,ry,rw,rh)
                            ctx.strokeStyle="#00c8ff";ctx.lineWidth=1;ctx.setLineDash([5,3]);ctx.strokeRect(rx,ry,rw,rh);ctx.setLineDash([])
                        }
                        var ph=playheadTick*ppt
                        ctx.strokeStyle="#ffcc00";ctx.lineWidth=1.5;ctx.beginPath();ctx.moveTo(ph,0);ctx.lineTo(ph,height);ctx.stroke()
                        ctx.fillStyle="#ffcc00";ctx.beginPath();ctx.moveTo(ph-5,0);ctx.lineTo(ph+5,0);ctx.lineTo(ph,8);ctx.closePath();ctx.fill()
                    }
                }

                MouseArea {
                    id: beatMouseH
                    anchors.fill:beatCanvas
                    acceptedButtons:Qt.LeftButton|Qt.RightButton; hoverEnabled:true

                    property bool nd:false
                    property bool nr:false
                    property  bool bs:false
                    property int hid:-1;
                    property real dto:0
                    property real dro:0
                    property  real rsd:0
                    property  real rsx:0

                    function tickAt(x){return x/pxPerTick}
                    function rowAt(y){return n_ROWS-1-Math.floor(y/laneH)}
                    function pitchAt(y){return rowToPitch(rowAt(y))}
                    function noteAt(x,y){
                        var t=tickAt(x),p=pitchAt(y)
                        for(var i=notes.length-1;i>=0;i--){var n=notes[i];if(n.pitch===p&&t>=n.tick&&t<n.tick+n.dur)return n}
                        return null
                    }
                    function onEdge(x,n){var ex=(n.tick+n.dur)*pxPerTick;return x>=ex-7&&x<=ex+3}

                    onPressed:(m)=>{
                        gridFlickB.interactive=false
                        var x=m.x,y=m.y,hit=noteAt(x,y)
                        if(awaitingPasteAnchor){_doPaste(snap(tickAt(x)),pitchAt(y));gridFlickB.interactive=true;return}
                        if(m.button===Qt.RightButton){if(hit)removeById(hit.id);gridFlickB.interactive=true;return}
                        if(activeTool==="draw"){
                            if(hit){if(onEdge(x,hit)){nr=true;hid=hit.id;rsx=x;rsd=hit.dur}
                                    else{nd=true;hid=hit.id;dto=tickAt(x)-hit.tick;dro=rowAt(y)-pitchToRow(hit.pitch);if(!hit.selected)clearSel();notes=notes.map(function(n){if(n.id===hit.id)n.selected=true;return n});selectedIds=[hit.id];beatCanvas.requestPaint()}}
                            else addNote(pitchAt(y),tickAt(x),cellTicks,drawVelocity)
                        } else if(activeTool==="select"){
                            if(hit){if(!(m.modifiers&Qt.ShiftModifier))clearSel();notes=notes.map(function(n){if(n.id===hit.id)n.selected=!n.selected;return n});selectedIds=notes.filter(function(n){return n.selected}).map(function(n){return n.id});beatCanvas.requestPaint()}
                            else{if(!(m.modifiers&Qt.ShiftModifier))clearSel();bs=true;beatCanvas.bx1=x;beatCanvas.by1=y;beatCanvas.bx2=x;beatCanvas.by2=y;beatCanvas.bdrag=true}
                        } else if(activeTool==="erase"){if(hit)removeById(hit.id)
                        } else if(activeTool==="velocity"){
                            if(hit){var lt=(n_ROWS-1-pitchToRow(hit.pitch))*laneH;var nv=Math.max(1,Math.min(127,Math.round((1.0-(y-lt)/laneH)*127)));notes=notes.map(function(n){if(n.id===hit.id)n.vel=nv;return n});beatCanvas.requestPaint()}
                        }
                    }

                    onPositionChanged:(m)=>{
                        var x=m.x,y=m.y
                        if(nd&&hid>=0){var tg=Math.max(0,snap(tickAt(x)-dto));var rg=Math.max(0,Math.min(n_ROWS-1,rowAt(y)-dro));notes=notes.map(function(n){if(n.id===hid){n.tick=tg;n.pitch=rowToPitch(rg)};return n});beatCanvas.requestPaint()
                        } else if(nr&&hid>=0){var nd2=Math.max(cellTicks/8,snap(rsd+(x-rsx)/pxPerTick));notes=notes.map(function(n){if(n.id===hid)n.dur=nd2;return n});beatCanvas.requestPaint()
                        } else if(bs){beatCanvas.bx2=x;beatCanvas.by2=y;beatCanvas.requestPaint()
                        } else if(activeTool==="erase"&&(m.buttons&Qt.LeftButton)){var h2=noteAt(x,y);if(h2)removeById(h2.id)}
                    }

                    onReleased:(m)=>{
                        gridFlickB.interactive=true
                        if(bs){
                            var x1=Math.min(beatCanvas.bx1,beatCanvas.bx2),y1=Math.min(beatCanvas.by1,beatCanvas.by2)
                            var x2=Math.max(beatCanvas.bx1,beatCanvas.bx2),y2=Math.max(beatCanvas.by1,beatCanvas.by2)
                            notes=notes.map(function(n){if(n.tick>=tickAt(x1)&&n.tick+n.dur<=tickAt(x2)&&n.pitch>=pitchAt(y2)&&n.pitch<=pitchAt(y1))n.selected=true;return n})
                            selectedIds=notes.filter(function(n){return n.selected}).map(function(n){return n.id})
                            beatCanvas.bdrag=false;beatCanvas.requestPaint()
                        }
                        nd=false;nr=false;bs=false;hid=-1
                    }

                    onWheel:(w)=>{
                        if(w.modifiers&Qt.ControlModifier){pxPerTick=Math.max(0.02,Math.min(0.8,pxPerTick*(w.angleDelta.y>0?1.12:0.89)));rc()}
                        else if(w.modifiers&Qt.ShiftModifier){laneH=Math.max(18,Math.min(100,laneH*(w.angleDelta.y>0?1.1:0.91)));rc()}
                        else gridFlickB.contentX=Math.max(0,gridFlickB.contentX-w.angleDelta.y*0.5)
                    }
                }
            }
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // KEYBOARD SHORTCUTS
    // ─────────────────────────────────────────────────────────────────────────
    Item {
        focus:true
        Keys.onPressed:(e)=>{
            switch(e.key){
                case Qt.Key_Space:  isPlaying?pause():play(); e.accepted=true; break
                case Qt.Key_Home:   stop(); e.accepted=true; break
                case Qt.Key_Tab:    viewMode=1-viewMode; e.accepted=true; break
                case Qt.Key_D:      activeTool="draw"; e.accepted=true; break
                case Qt.Key_S:      activeTool="select"; e.accepted=true; break
                case Qt.Key_E:      activeTool="erase"; e.accepted=true; break
                case Qt.Key_L:      activeTool="line"; e.accepted=true; break
                case Qt.Key_Q:      quantizeSelected(); e.accepted=true; break
                case Qt.Key_M:      muteToggle(); e.accepted=true; break
                case Qt.Key_Delete: case Qt.Key_Backspace: deleteSelected(); e.accepted=true; break
                case Qt.Key_Escape: awaitingPasteAnchor=false; clearSel(); e.accepted=true; break
                case Qt.Key_V:
                    if(e.modifiers&Qt.ControlModifier){initiatePaste();e.accepted=true}
                    else{activeTool="velocity";e.accepted=true} break
                case Qt.Key_C:
                    if(e.modifiers&Qt.ControlModifier){copySelected();e.accepted=true}
                    else{activeTool="curve";e.accepted=true} break
                case Qt.Key_X: if(e.modifiers&Qt.ControlModifier){cutSelected();e.accepted=true} break
                case Qt.Key_A: if(e.modifiers&Qt.ControlModifier){selectAll();e.accepted=true} break
                case Qt.Key_R:
                    if(e.modifiers&Qt.ControlModifier){reverseSelected();e.accepted=true}
                    else{isRecording=!isRecording;e.accepted=true} break
                case Qt.Key_Up:    transposeSelected(e.modifiers&Qt.ShiftModifier?12:1); e.accepted=true; break
                case Qt.Key_Down:  transposeSelected(e.modifiers&Qt.ShiftModifier?-12:-1); e.accepted=true; break
                case Qt.Key_Right: if(e.modifiers&Qt.ControlModifier){stretchSelected(1.25);e.accepted=true} break
                case Qt.Key_Left:  if(e.modifiers&Qt.ControlModifier){stretchSelected(0.8); e.accepted=true} break
            }
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // FILE DIALOG
    // ─────────────────────────────────────────────────────────────────────────
    FileDialog {
        id: fileDialog
        title:"Open MIDI File"; nameFilters:["MIDI Files (*.mid *.midi)","All Files (*)"]
        onAccepted:{
            if(!backend||!backend.parseMidiFile){toast("Backend MIDI parsing unavailable");return}
            var json=backend.parseMidiFile(selectedFile.toString()); if(!json)return
            var d=JSON.parse(json); if(!d||!d.notes)return
            notes=[]
            d.notes.forEach(function(n){
                notes.push({id:_uid++,pitch:Math.max(mIDI_LO,Math.min(mIDI_HI,n.pitch)),
                            tick:n.tick||0,dur:n.duration||cellTicks,vel:n.velocity||80,muted:false,selected:false})
            })
            notes=notes.slice()
            if(d.bpm)bpm=d.bpm; if(d.bars)totalBars=d.bars; rc()
            toast("Loaded "+notes.length+" notes")
        }
    }

    // ─────────────────────────────────────────────────────────────────────────
    // STATUS TOAST
    // ─────────────────────────────────────────────────────────────────────────
    Rectangle {
        id: toastBox
        anchors.horizontalCenter:parent.horizontalCenter; anchors.bottom:parent.bottom; anchors.bottomMargin:14
        width:toastTxt.width+28; height:30; radius:6
        color:"#00e5ff10"; border.color:"#00e5ff44"; border.width:1
        visible:false; opacity:0; z:999
        Text{id:toastTxt;anchors.centerIn:parent;color:"#00e5ff";font.pixelSize:11;font.family:"Monospace"}
        Timer{id:toastHideTimer;interval:2800;onTriggered:toastHideAnim.restart()}
        SequentialAnimation{id:toastHideAnim
            NumberAnimation{target:toastBox;property:"opacity";to:0;duration:400;easing.type:Easing.OutCubic}
            ScriptAction{script:toastBox.visible=false}}
    }

    // ─────────────────────────────────────────────────────────────────────────
    // INIT
    // ─────────────────────────────────────────────────────────────────────────
    Component.onCompleted: {
        console.log("LEPP MIDI Editor ready")
        if (backend) {
            config    = backend.backendConfig
            whiteKeys = config.WHITE_KEYS||[]
            blackKeys = (config.BLACK_KEYS||[]).filter(function(n){return n!=""})
            keyMap    = config.KEYBOARD_BINDINGS||{}
        }
        toast("Ready  ·  D=Draw  S=Select  E=Erase  L=Line  C=Curve  Space=Play  Tab=Switch Mode")
    }
}

