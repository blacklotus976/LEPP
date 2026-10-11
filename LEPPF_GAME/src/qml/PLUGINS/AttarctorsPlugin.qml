// import QtQuick 6.5
// import QtQuick.Controls 6.5
// import QtWebEngine 6.5
// import "../plugin_interfaces"
//
// Plugin2DInterface {
//     id: root
//     pluginName: "Attractors"
//
//     property var  noteActive88:  new Array(88).fill(false)
//     property var  noteHitRate88: new Array(88).fill(0.0)
//     property bool webReady:      false
//     property int  attractorMode: 0
//     property real chaos:         0.5
//     property real tension:       0.0
//     property real colourMode:    0.0
//     property bool settingsOpen:  false
//
//     readonly property var attractorNames: [
//         "LORENZ","ROSSLER","THOMAS","HALVORSEN","AIZAWA",
//         "BURKE-SHAW","DADRAS","SPROTT-C","RABIN-FAB","CHEN"
//     ]
//
//     function noteNameToIndex(name) {
//         var nm={'C':0,'C#':1,'Db':1,'D':2,'D#':3,'Eb':3,'E':4,'F':5,
//                 'F#':6,'Gb':6,'G':7,'G#':8,'Ab':8,'A':9,'A#':10,'Bb':10,'B':11}
//         var m=name.match(/^([A-G][#b]?)(\d+)$/)
//         if(!m) return -1
//         return Math.max(0,Math.min(87,(parseInt(m[2])+1)*12+nm[m[1]]-9))
//     }
//
//     function onNoteEvent(note, isPressed) {
//         var idx=root.noteNameToIndex(note); if(idx<0) return
//         var arr=root.noteActive88.slice(); arr[idx]=isPressed; root.noteActive88=arr
//         if(isPressed){
//             var r2=root.noteHitRate88.slice(); r2[idx]=Math.min(r2[idx]+1,20)
//             root.noteHitRate88=r2
//         }
//     }
//
//     onAttractorModeChanged: {
//         if(root.webReady)
//             webView.runJavaScript("resetParticles("+root.attractorMode+")")
//     }
//
//     Timer {
//         interval:32; repeat:true; running:root.webReady
//         onTriggered: {
//             var rates=root.noteHitRate88.slice()
//             var totalRate=0, activeNotes=[], bW=0, mW=0, tW=0
//             for(var i=0;i<88;i++){
//                 rates[i]*=0.92; totalRate+=rates[i]
//                 if(root.noteActive88[i]) activeNotes.push(i)
//                 if(i<29) bW+=rates[i]; else if(i<59) mW+=rates[i]; else tW+=rates[i]
//             }
//             root.noteHitRate88=rates
//             var sumP=0,sumW=0
//             for(var j=0;j<88;j++){
//                 var w2=rates[j]+(root.noteActive88[j]?0.2:0); sumP+=j*w2; sumW+=w2
//             }
//             root.chaos+=((sumW>0.01?(sumP/sumW)/87.0:0.5)-root.chaos)*0.04
//             var ten=0,disMap=[0,0.9,0.3,0.1,0.2,0.1,1.0,0.1,0.2,0.1,0.3,0.8]
//             for(var k=0;k<activeNotes.length-1;k++)
//                 ten=Math.max(ten,disMap[(activeNotes[k+1]-activeNotes[k])%12]||0)
//             root.tension+=(ten-root.tension)*0.06
//             var activeStr=activeNotes.join(",")
//             webView.runJavaScript(
//                 "setParams("+root.attractorMode+","+
//                 root.chaos.toFixed(4)+","+root.tension.toFixed(4)+","+
//                 totalRate.toFixed(3)+","+bW.toFixed(3)+","+mW.toFixed(3)+","+
//                 tW.toFixed(3)+","+root.colourMode+",'"+activeStr+"')")
//         }
//     }
//
//     Rectangle {
//         id:settingsBtn; anchors.top:parent.top; anchors.right:parent.right; anchors.margins:12
//         width:36;height:36;radius:18; z:10
//         color:root.settingsOpen?Qt.rgba(1,1,1,0.18):Qt.rgba(1,1,1,0.07)
//         border.color:Qt.rgba(1,1,1,0.15)
//         Text{anchors.centerIn:parent;text:"⚙";color:"white";font.pixelSize:16}
//         MouseArea{anchors.fill:parent;onClicked:root.settingsOpen=!root.settingsOpen}
//     }
//     Rectangle {
//         anchors.top:settingsBtn.bottom; anchors.right:parent.right
//         anchors.topMargin:6; anchors.rightMargin:12
//         width:210; height:panelCol.height+24; radius:12; z:10
//         color:Qt.rgba(0,0,0,0.88); border.color:Qt.rgba(1,1,1,0.1)
//         visible:root.settingsOpen
//         Column {
//             id:panelCol; anchors.top:parent.top; anchors.left:parent.left
//             anchors.margins:14; spacing:9; width:parent.width-28
//             Text{text:"COLOUR MODE";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
//             Rectangle{width:parent.width;height:28;radius:7
//                 color:root.colourMode<0.5?"#0d2a1a":Qt.rgba(1,1,1,0.05)
//                 border.color:root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.1)
//                 Text{anchors.centerIn:parent;text:"✦ HIGHLIGHT"
//                      color:root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.3);font.pixelSize:10;font.family:"Courier New"}
//                 MouseArea{anchors.fill:parent;onClicked:root.colourMode=0.0}}
//             Rectangle{width:parent.width;height:28;radius:7
//                 color:root.colourMode>0.5?"#0d2a1a":Qt.rgba(1,1,1,0.05)
//                 border.color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.1)
//                 Text{anchors.centerIn:parent;text:"◆ ONLY"
//                      color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.3);font.pixelSize:10;font.family:"Courier New"}
//                 MouseArea{anchors.fill:parent;onClicked:root.colourMode=1.0}}
//             Text{text:"PARTICLES";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
//             Row{spacing:8
//                 Slider{id:pSlider;from:0;to:5;stepSize:1;value:1;width:130
//                     onMoved:{
//                         var sz=[64,128,256,512,768,1024][Math.round(value)]
//                         if(root.webReady) webView.runJavaScript("setSize("+sz+")")
//                     }}
//                 Text{text:["4K","16K","65K","262K","590K","1M"][Math.round(pSlider.value)]
//                      color:"#33ffbb";font.pixelSize:10;anchors.verticalCenter:parent.verticalCenter}}
//             Text{text:"ATTRACTOR";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
//             Repeater{model:root.attractorNames.length
//                 Rectangle{required property int index;width:panelCol.width;height:24;radius:5
//                     property bool sel:root.attractorMode===index
//                     color:sel?"#0d2a1a":Qt.rgba(1,1,1,0.04);border.color:sel?"#33ffbb":Qt.rgba(1,1,1,0.06)
//                     Text{anchors.centerIn:parent;text:root.attractorNames[index]
//                          color:sel?"#33ffbb":Qt.rgba(1,1,1,0.3);font.pixelSize:9;font.family:"Courier New"}
//                     MouseArea{anchors.fill:parent;onClicked:root.attractorMode=index}}}
//             Text{text:"chaos:"+root.chaos.toFixed(2)+"  ten:"+root.tension.toFixed(2)
//                 color:Qt.rgba(1,1,1,0.22);font.pixelSize:9;font.family:"Courier New"}
//         }
//     }
//     Text{anchors.top:parent.top;anchors.left:parent.left;anchors.margins:10; z:10
//         color:Qt.rgba(1,1,1,0.3);font.pixelSize:9;font.family:"Courier New"
//         text:root.attractorNames[root.attractorMode]}
//     Rectangle{id:popup;anchors.centerIn:parent;width:420;height:160;radius:16; z:999
//         color:Qt.rgba(0,0,0,0.92);border.color:Qt.rgba(1,1,1,0.12);visible:true
//         Column{anchors.centerIn:parent;spacing:14;width:parent.width-48
//             Text{width:parent.width
//                 text:"For the people using this — please try the Fractal Explorer version (as this is a mere spinning orb from outside). If it's not yet available, please someone build it. It will be sooooo much more fun."
//                 color:Qt.rgba(1,1,1,0.75);font.pixelSize:12;font.family:"Courier New"
//                 wrapMode:Text.WordWrap;horizontalAlignment:Text.AlignHCenter}
//             Rectangle{anchors.horizontalCenter:parent.horizontalCenter;width:80;height:28;radius:14
//                 color:okma.containsMouse?"#1a4a2a":"#0d2a1a";border.color:"#33ffbb"
//                 Behavior on color{ColorAnimation{duration:80}}
//                 Text{anchors.centerIn:parent;text:"OK ✓";color:"#33ffbb";font.pixelSize:11;font.family:"Courier New"}
//                 MouseArea{id:okma;anchors.fill:parent;hoverEnabled:true;onClicked:popup.visible=false}}
//         }
//     }
//
//     WebEngineView {
//         id:webView; anchors.fill:parent; backgroundColor:"black"
//         onJavaScriptConsoleMessage:(lvl,msg,line,src)=>{ console.log("JS["+line+"]:"+msg) }
//         onLoadingChanged:(req)=>{
//             if(req.status===WebEngineView.LoadSucceededStatus){ root.webReady=true }
//         }
//         Component.onCompleted: loadHtml(root.html,"")
//     }
//
//     property string html: ""
//     Component.onCompleted: {
//         var h=[]
//         h.push("<!DOCTYPE html><html><head>")
//         h.push("<style>body{margin:0;overflow:hidden;background:#000}</style>")
//         h.push("</head><body>")
//         h.push("<script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'><\/script>")
//         h.push("<script>")
//         h.push("window.addEventListener('load',function(){")
//         h.push("if(typeof THREE==='undefined'){document.body.innerHTML='<p style=color:red>THREE missing</p>';return;}")
//         h.push("var SZ=128;")
//         h.push("var scene=new THREE.Scene();")
//         h.push("var camera=new THREE.PerspectiveCamera(60,innerWidth/innerHeight,0.1,2000);")
//         h.push("camera.position.z=60;")
//         h.push("var targetCamZ=60,measuredRadius=20,lastMeasure=0,smoothSp=0;")
//         h.push("var renderer=new THREE.WebGLRenderer({antialias:false});")
//         h.push("renderer.setPixelRatio(1);renderer.setSize(innerWidth,innerHeight);")
//         h.push("document.body.appendChild(renderer.domElement);")
//         h.push("var gl=renderer.getContext();")
//         h.push("gl.getExtension('OES_texture_float');")
//         h.push("gl.getExtension('OES_texture_float_linear');")
//         h.push("var rtParams={type:THREE.FloatType,format:THREE.RGBAFormat,minFilter:THREE.NearestFilter,magFilter:THREE.NearestFilter,depthBuffer:false,stencilBuffer:false};")
//         h.push("var rtA=new THREE.WebGLRenderTarget(SZ,SZ,rtParams);")
//         h.push("var rtB=new THREE.WebGLRenderTarget(SZ,SZ,rtParams);")
//         h.push("var current=rtA,next=rtB;")
//         h.push("var blitCam=new THREE.OrthographicCamera(-1,1,1,-1,0,1);")
//         h.push("var blitScene=new THREE.Scene();")
//         h.push("var blitMat=new THREE.ShaderMaterial({uniforms:{tex:{value:null}},vertexShader:'varying vec2 vUv;void main(){vUv=uv;gl_Position=vec4(position.xy,0.0,1.0);}',fragmentShader:'precision highp float;uniform sampler2D tex;varying vec2 vUv;void main(){gl_FragColor=texture2D(tex,vUv);}'});")
//         h.push("blitScene.add(new THREE.Mesh(new THREE.PlaneGeometry(2,2),blitMat));")
//         h.push("function doBlit(tex,rt){blitMat.uniforms.tex.value=tex;renderer.setRenderTarget(rt);renderer.render(blitScene,blitCam);renderer.setRenderTarget(null);}")
//
//         // Seeds: [cx, cy, cz, spread] — start particles on the known attractor basin
//         // Rossler: center near (0,-5,0) at default params, spread 1.0
//         // Aizawa:  lives near (0.1,0,0.5), extremely tight spread 0.05
//         // SprottC: lives near (0.5,0.5,0.5), spread 0.1
//         // RabFab:  lives near (0.1,0.1,0.3), spread 0.05
//         h.push("var seeds=[")
//         h.push("  [0.1,0,10,1.5],")   // 0 Lorenz
//         h.push("  [0,-5,0,1.0],")     // 1 Rossler — center of spiral
//         h.push("  [1,1,1,1.5],")      // 2 Thomas
//         h.push("  [1,1,1,1.5],")      // 3 Halvorsen
//         h.push("  [0.1,0,0.5,0.05],") // 4 Aizawa — must start ON attractor
//         h.push("  [0.1,0,0,1.5],")    // 5 Burke-Shaw
//         h.push("  [1,1,1,1.2],")      // 6 Dadras
//         h.push("  [0.5,0.5,0.5,0.1],")// 7 Sprott-C
//         h.push("  [0.1,0.1,0.3,0.05],")// 8 Rabin-Fab — must start ON attractor
//         h.push("  [0.1,0,15,1.5]")    // 9 Chen
//         h.push("];")
//
//         h.push("function buildInit(mode,sz){")
//         h.push("  var s=seeds[mode]||seeds[0],a=new Float32Array(sz*sz*4);")
//         h.push("  for(var i=0;i<sz*sz;i++){")
//         h.push("    a[i*4  ]=(Math.random()-0.5)*s[3]+s[0];")
//         h.push("    a[i*4+1]=(Math.random()-0.5)*s[3]+s[1];")
//         h.push("    a[i*4+2]=(Math.random()-0.5)*s[3]+s[2];")
//         h.push("    a[i*4+3]=1.0;")
//         h.push("  }")
//         h.push("  var t=new THREE.DataTexture(a,sz,sz,THREE.RGBAFormat,THREE.FloatType);")
//         h.push("  t.needsUpdate=true;return t;")
//         h.push("}")
//
//         // Update shader
//         // dt values — Rossler needs 0.005 (stable), Aizawa needs 0.04
//         // Variables renamed per-attractor to avoid any GLSL scoping issues
//         h.push("var updateMat=new THREE.ShaderMaterial({")
//         h.push("  uniforms:{texPos:{value:null},uMode:{value:0},uChaos:{value:0.5},uTension:{value:0.0},uDt:{value:0.009},uRx:{value:0.1},uRy:{value:0.0},uRz:{value:8.0},uRsp:{value:0.5}},")
//         h.push("  vertexShader:['varying vec2 vUv;','void main(){','vUv=uv;','gl_Position=vec4(position.xy,0.0,1.0);','}'].join('\\n'),")
//         h.push("  fragmentShader:[")
//         h.push("    'precision highp float;',")
//         h.push("    'uniform sampler2D texPos;',")
//         h.push("    'uniform int uMode;',")
//         h.push("    'uniform float uChaos,uTension,uDt,uRx,uRy,uRz,uRsp;',")
//         h.push("    'varying vec2 vUv;',")
//         h.push("    'vec3 deriv(vec3 p){',")
//         h.push("    '  float x=p.x,y=p.y,z=p.z,ch=uChaos,te=uTension;',")
//         // Lorenz: rho from chaos, sigma from tension
//         h.push("    '  if(uMode==0){float rh=14.0+ch*21.0,sg=8.0+te*4.0;return vec3(sg*(y-x),x*(rh-z)-y,x*y-2.667*z);}',")
//         // Rossler: c from chaos, a from tension. Unique var names rC,rA
//         h.push("    '  if(uMode==1){float rC=3.0+ch*3.0,rA=0.15+te*0.15;return vec3(-y-z,x+rA*y,0.2+z*(x-rC));}',")
//         // Thomas: b from chaos. Unique var tB
//         h.push("    '  if(uMode==2){float tB=0.15-ch*0.1;return vec3(sin(y)-tB*x,sin(z)-tB*y,sin(x)-tB*z);}',")
//         // Halvorsen: a from chaos. Unique var hA
//         h.push("    '  if(uMode==3){float hA=1.89-ch*0.59;return vec3(-hA*x-4.0*y-4.0*z-y*y,-hA*y-4.0*z-4.0*x-z*z,-hA*z-4.0*x-4.0*y-x*x);}',")
//         // Aizawa: e from tension, a from chaos. Unique vars aE,aA
//         h.push("    '  if(uMode==4){float aE=0.1+te*0.3,aA=0.9+ch*0.1;return vec3((z-0.7)*x-3.5*y,3.5*x+(z-0.7)*y,0.6+aA*z-z*z*z/3.0-(x*x+y*y)*(1.0+aE*z)+0.1*z*x*x*x);}',")
//         // Burke-Shaw: s from chaos, v from tension. Unique vars bS,bV
//         h.push("    '  if(uMode==5){float bS=10.0+ch*5.0,bV=4.1+te*0.3;return vec3(-bS*(x+y),-y-bS*x*z,bS*x*y+bV);}',")
//         // Dadras: p from tension, e from chaos. Unique vars dP,dE
//         h.push("    '  if(uMode==6){float dP=2.5+te*1.0,dE=1.5+ch;return vec3(y-dP*x+2.7*y*z,9.0*y-x*z+z,1.7*x*y-dE*z);}',")
//         // Sprott-C: constant from chaos
//         h.push("    '  if(uMode==7){return vec3(y*z,x-y,1.0-x*y+ch*0.5);}',")
//         // Rabin-Fab: gamma from chaos, alpha from tension. Unique vars rfG,rfA
//         h.push("    '  if(uMode==8){float rfG=0.1+ch*0.2,rfA=0.1+te*0.1;return vec3(y*(z-1.0+x*x)+rfG*x,x*(3.0*z+1.0-x*x)+rfG*y,-2.0*z*(rfA+x*y));}',")
//         // Chen: b from chaos, c from tension. Unique vars cnB,cnC
//         h.push("    '  float cnB=3.0+ch*2.0,cnC=28.0+te*7.0;return vec3(35.0*(y-x),(cnC-35.0)*x-x*z+cnC*y,x*y-cnB*z);',")
//         h.push("    '}',")
//         h.push("    'void main(){',")
//         h.push("    '  vec3 pos=texture2D(texPos,vUv).rgb;',")
//         h.push("    '  vec3 np=pos+deriv(pos)*uDt;',")
//         h.push("    '  if(length(np)>80.0){float sx=vUv.x*127.3+vUv.y*311.7;np=vec3(uRx+sin(sx)*uRsp,uRy+cos(sx)*uRsp,uRz+sin(sx*2.1)*uRsp);}',")
//         h.push("    '  gl_FragColor=vec4(np,1.0);',")
//         h.push("    '}'")
//         h.push("  ].join('\\n')")
//         h.push("});")
//         h.push("var updateScene=new THREE.Scene();")
//         h.push("updateScene.add(new THREE.Mesh(new THREE.PlaneGeometry(2,2),updateMat));")
//
//         // Note texture
//         h.push("var noteTexData=new Uint8Array(88*4);")
//         h.push("var noteTex=new THREE.DataTexture(noteTexData,88,1,THREE.RGBAFormat,THREE.UnsignedByteType);")
//         h.push("noteTex.magFilter=THREE.NearestFilter;noteTex.minFilter=THREE.NearestFilter;noteTex.needsUpdate=true;")
//
//         // Points shader — 89 colour slots (88 notes + white)
//         h.push("var pointsMat=new THREE.ShaderMaterial({")
//         h.push("  uniforms:{texPos:{value:null},uScale:{value:1.0},uBrightness:{value:0.85},uColourMode:{value:0.0},uNoteTex:{value:noteTex},uSZ:{value:128.0}},")
//         h.push("  vertexShader:[")
//         h.push("    'precision highp float;',")
//         h.push("    'uniform sampler2D texPos;',")
//         h.push("    'uniform float uScale,uSZ;',")
//         h.push("    'varying float vHue;',")
//         h.push("    'void main(){',")
//         h.push("    '  vec3 p=texture2D(texPos,uv).rgb*uScale;',")
//         h.push("    '  float pid=floor(uv.y*uSZ)*uSZ+floor(uv.x*uSZ);',")
//         h.push("    '  vHue=mod(pid,89.0)/89.0;',")
//         h.push("    '  gl_PointSize=1.5;',")
//         h.push("    '  gl_Position=projectionMatrix*modelViewMatrix*vec4(p,1.0);',")
//         h.push("    '}'")
//         h.push("  ].join('\\n'),")
//         h.push("  fragmentShader:[")
//         h.push("    'precision highp float;',")
//         h.push("    'varying float vHue;',")
//         h.push("    'uniform float uBrightness,uColourMode;',")
//         h.push("    'uniform sampler2D uNoteTex;',")
//         h.push("    'vec3 hsv2rgb(float h,float s,float v){',")
//         h.push("    '  vec4 K=vec4(1.0,2.0/3.0,1.0/3.0,3.0);',")
//         h.push("    '  vec3 q=abs(fract(vec3(h)+K.xyz)*6.0-K.www);',")
//         h.push("    '  return v*mix(K.xxx,clamp(q-K.xxx,0.0,1.0),s);',")
//         h.push("    '}',")
//         h.push("    'void main(){',")
//         h.push("    '  float slot=floor(vHue*89.0);',")
//         h.push("    '  bool isW=(slot>=88.0);',")
//         h.push("    '  float nIdx=min(slot,87.0);',")
//         h.push("    '  float tc=(nIdx+0.5)/88.0;',")
//         h.push("    '  float act=texture2D(uNoteTex,vec2(tc,0.5)).r;',")
//         h.push("    '  vec3 col=isW?vec3(uBrightness):hsv2rgb(nIdx/88.0,0.9,uBrightness);',")
//         h.push("    '  vec3 outC=col;',")
//         h.push("    '  if(uColourMode>0.5){',")
//         h.push("    '    if(isW){outC=vec3(uBrightness*0.8);}',")
//         h.push("    '    else if(act>0.5){outC=col*1.6;}',")
//         h.push("    '    else{outC=vec3(0.0);}',")
//         h.push("    '  }else{',")
//         h.push("    '    if(act>0.5){outC=col*1.8;}',")
//         h.push("    '  }',")
//         h.push("    '  gl_FragColor=vec4(outC,0.75);',")
//         h.push("    '}'")
//         h.push("  ].join('\\n'),")
//         h.push("  blending:THREE.AdditiveBlending,depthTest:false,depthWrite:false,transparent:true")
//         h.push("});")
//
//         // Geometry
//         h.push("function buildGeo(sz){")
//         h.push("  var n=sz*sz,uv2=new Float32Array(n*2);")
//         h.push("  for(var i=0;i<n;i++){uv2[i*2]=((i%sz)+0.5)/sz;uv2[i*2+1]=(Math.floor(i/sz)+0.5)/sz;}")
//         h.push("  var g=new THREE.BufferGeometry();")
//         h.push("  g.setAttribute('position',new THREE.BufferAttribute(new Float32Array(n*3),3));")
//         h.push("  g.setAttribute('uv',new THREE.BufferAttribute(uv2,2));")
//         h.push("  return g;")
//         h.push("}")
//         h.push("var points=new THREE.Points(buildGeo(SZ),pointsMat);")
//         h.push("var group=new THREE.Group();group.add(points);scene.add(group);")
//
//         // dt per attractor — Rossler 0.005 (stable spiral), Aizawa 0.04
//         h.push("var dts=[0.009,0.005,0.10,0.055,0.04,0.006,0.045,0.06,0.035,0.006];")
//         // scales: visual_units * scale ≈ 25 for comfortable framing
//         // Lorenz:20*0.55, Rossler:15*1.4, Thomas:4*4, Halvorsen:4*3.5
//         // Aizawa:1.5*25, BurkeShaw:10*1.1, Dadras:6*2.5
//         // SprottC:2*25, RabFab:2*18, Chen:25*0.55
//         h.push("var scales=[0.55,1.4,4.0,3.5,25.0,1.1,2.5,25.0,18.0,0.55];")
//         // initCamZ: where camera starts for each attractor (snaps immediately)
//         h.push("var initCamZ=[60,45,80,70,90,55,65,90,65,65];")
//         h.push("var curMode=0,curRate=0,axisX=0,axisY=1,axisZ=0,spinAngle=0;")
//
//         // Reset function
//         // warmup steps: Rossler needs 400 at dt=0.005, Aizawa/SprottC/RabFab need 600
//         h.push("var warmups=[200,400,300,300,600,200,300,600,600,200];")
//         h.push("function resetToMode(mode,sz){")
//         h.push("  sz=sz||SZ;")
//         h.push("  var init=buildInit(mode,sz);")
//         h.push("  doBlit(init,rtA);doBlit(init,rtB);")
//         h.push("  current=rtA;next=rtB;")
//         h.push("  updateMat.uniforms.uMode.value=mode;")
//         h.push("  var rc=seeds[mode]||seeds[0];")
//         h.push("  updateMat.uniforms.uRx.value=rc[0];")
//         h.push("  updateMat.uniforms.uRy.value=rc[1];")
//         h.push("  updateMat.uniforms.uRz.value=rc[2];")
//         h.push("  updateMat.uniforms.uRsp.value=Math.max(Math.min(rc[3]*0.5,0.4),0.04);")
//         h.push("  updateMat.uniforms.uDt.value=dts[mode]||0.009;")
//         h.push("  var nw=warmups[mode]||200;")
//         h.push("  function runN(n){for(var w=0;w<n;w++){updateMat.uniforms.texPos.value=current.texture;renderer.setRenderTarget(next);renderer.render(updateScene,blitCam);renderer.setRenderTarget(null);var t2=current;current=next;next=t2;}}")
//         h.push("  runN(Math.min(nw,150));")
//         h.push("  var rem=nw-150;")
//         h.push("  function doMore(){if(rem<=0)return;runN(50);rem-=50;setTimeout(doMore,0);}")
//         h.push("  if(rem>0)setTimeout(doMore,0);")
//         h.push("}")
//
//         // Public API
//         h.push("window.resetParticles=function(mode){")
//         h.push("  curMode=mode;")
//         h.push("  measuredRadius=20;")
//         h.push("  targetCamZ=initCamZ[mode]||60;")
//         h.push("  camera.position.z=targetCamZ;")
//         h.push("  resetToMode(mode,SZ);")
//         h.push("};")
//         h.push("window.setSize=function(sz){")
//         h.push("  SZ=sz;rtA.dispose();rtB.dispose();")
//         h.push("  rtA=new THREE.WebGLRenderTarget(sz,sz,rtParams);")
//         h.push("  rtB=new THREE.WebGLRenderTarget(sz,sz,rtParams);")
//         h.push("  current=rtA;next=rtB;")
//         h.push("  group.remove(points);")
//         h.push("  points=new THREE.Points(buildGeo(sz),pointsMat);")
//         h.push("  group.add(points);")
//         h.push("  pointsMat.uniforms.uSZ.value=sz;")
//         h.push("  resetToMode(curMode,sz);")
//         h.push("};")
//         h.push("window.setParams=function(mode,chaos,tension,rate,bass,mid,treble,colMode,activeStr){")
//         h.push("  curMode=parseInt(mode);curRate=parseFloat(rate);")
//         h.push("  updateMat.uniforms.uMode.value=parseInt(mode);")
//         h.push("  updateMat.uniforms.uChaos.value=parseFloat(chaos);")
//         h.push("  updateMat.uniforms.uTension.value=parseFloat(tension);")
//         h.push("  updateMat.uniforms.uDt.value=dts[parseInt(mode)]||0.009;")
//         h.push("  pointsMat.uniforms.uColourMode.value=parseFloat(colMode);")
//         h.push("  pointsMat.uniforms.uBrightness.value=0.7+parseFloat(rate)*0.01;")
//         h.push("  var an=activeStr?activeStr.split(',').filter(function(s){return s!='';}).map(Number):[];")
//         h.push("  for(var i=0;i<88;i++)noteTexData[i*4]=0;")
//         h.push("  for(var j=0;j<an.length;j++){var nv=an[j];if(nv>=0&&nv<88)noteTexData[nv*4]=255;}")
//         h.push("  noteTex.needsUpdate=true;")
//         h.push("  var bv=parseFloat(bass),mv=parseFloat(mid),tv=parseFloat(treble);")
//         h.push("  var tot=bv+mv+tv+0.001;")
//         h.push("  axisX+=(bv/tot-axisX)*0.08;")
//         h.push("  axisY+=(tv/tot-axisY)*0.08;")
//         h.push("  axisZ+=(mv/tot-axisZ)*0.08;")
//         h.push("};")
//
//         h.push("resetToMode(0,SZ);")
//
//         // Animate
//         h.push("function animate(){")
//         h.push("  requestAnimationFrame(animate);")
//         h.push("  updateMat.uniforms.texPos.value=current.texture;")
//         h.push("  renderer.setRenderTarget(next);renderer.render(updateScene,blitCam);renderer.setRenderTarget(null);")
//         h.push("  var tmp=current;current=next;next=tmp;")
//         h.push("  smoothSp+=(Math.min(curRate*0.0015,0.022)-smoothSp)*0.06;")
//         h.push("  spinAngle+=smoothSp;")
//         h.push("  var ax=axisX,ay=axisY,az=axisZ,len=Math.sqrt(ax*ax+ay*ay+az*az);")
//         h.push("  if(len<0.001){ay=1;}else{ax/=len;ay/=len;az/=len;}")
//         h.push("  var c=Math.cos(spinAngle),s=Math.sin(spinAngle),t=1-c;")
//         h.push("  group.setRotationFromMatrix(new THREE.Matrix4().set(")
//         h.push("    t*ax*ax+c,    t*ax*ay-s*az, t*ax*az+s*ay, 0,")
//         h.push("    t*ax*ay+s*az, t*ay*ay+c,    t*ay*az-s*ax, 0,")
//         h.push("    t*ax*az-s*ay, t*ay*az+s*ax, t*az*az+c,    0,")
//         h.push("    0,0,0,1));")
//         h.push("  var sc=scales[curMode]||1.0;")
//         h.push("  pointsMat.uniforms.texPos.value=current.texture;")
//         h.push("  pointsMat.uniforms.uScale.value=sc;")
//         // Auto-zoom: sample center 3x3 pixels of position texture
//         h.push("  var now=Date.now();")
//         h.push("  if(now-lastMeasure>600){")
//         h.push("    lastMeasure=now;")
//         h.push("    var cx=Math.floor(SZ/2),buf=new Float32Array(9*4);")
//         h.push("    try{renderer.readRenderTargetPixels(current,cx-1,cx-1,3,3,buf);}catch(e){}")
//         h.push("    var rSum=0,rCnt=0;")
//         h.push("    for(var ri=0;ri<9;ri++){")
//         h.push("      var rpx=buf[ri*4],rpy=buf[ri*4+1],rpz=buf[ri*4+2];")
//         h.push("      var rr=Math.sqrt(rpx*rpx+rpy*rpy+rpz*rpz);")
//         h.push("      if(rr>0.001&&rr<500.0){rSum+=rr;rCnt++;}")
//         h.push("    }")
//         h.push("    if(rCnt>0){var avg=(rSum/rCnt)*sc;measuredRadius=measuredRadius*0.7+avg*0.3;}")
//         h.push("  }")
//         h.push("  targetCamZ+=(Math.max(measuredRadius*2.5,10)-targetCamZ)*0.015;")
//         h.push("  camera.position.z=targetCamZ;")
//         h.push("  renderer.render(scene,camera);")
//         h.push("}")
//         h.push("animate();")
//         h.push("window.addEventListener('resize',function(){camera.aspect=innerWidth/innerHeight;camera.updateProjectionMatrix();renderer.setSize(innerWidth,innerHeight);});")
//         h.push("});")
//         h.push("<\/script>")
//         h.push("</body></html>")
//         root.html = h.join("\n")
//     }
// }
import QtQuick 6.5
import QtQuick.Controls 6.5
import QtWebEngine 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: root
    pluginName: "Attractors"

    property var  noteActive88:  new Array(88).fill(false)
    property var  noteHitRate88: new Array(88).fill(0.0)
    property bool webReady:      false
    property int  attractorMode: 0
    property real chaos:         0.5
    property real tension:       0.0
    property real colourMode:    0.0
    property bool settingsOpen:  false

    // ── New musical signals
    property real ratio:   0.5   // harmonic rationality of held notes (0=irrational, 1=simple ratio)
    property real poly:    0.0   // polyphony density (0=single note, 1=10+ notes)
    property real melody:  0.5   // melodic direction (0=descending, 0.5=static, 1=ascending)

    // Internal melody tracking
    property int  lastNotePressed: -1
    property int  prevNotePressed: -1

    readonly property var attractorNames: [
        "LORENZ","THOMAS","HALVORSEN","AIZAWA",
        "BURKE-SHAW","DADRAS","SPROTT-C","RABIN-FAB","CHEN",
        "DEQUAN-LI","NOSE-HOOVER","HADLEY","NEWTON-LEIPNIK"
    ]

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
            var r2=root.noteHitRate88.slice(); r2[idx]=Math.min(r2[idx]+1,20)
            root.noteHitRate88=r2
            // Track melodic direction: signed interval from prev to current note
            if(root.lastNotePressed>=0){
                root.prevNotePressed=root.lastNotePressed
                var dir=(idx-root.lastNotePressed)/87.0   // range -1..+1
                // Accumulate into melody (0=down, 0.5=flat, 1=up)
                var target=0.5+dir*0.5
                root.melody+=(target-root.melody)*0.35
            }
            root.lastNotePressed=idx
        }
    }

    onAttractorModeChanged: {
        if(root.webReady)
            webView.runJavaScript("resetParticles("+root.attractorMode+")")
    }

    Timer {
        interval:32; repeat:true; running:root.webReady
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

            // ── Polyphony: how many notes are held right now, normalised 0-1
            var polyTarget=Math.min(activeNotes.length/10.0,1.0)
            root.poly+=(polyTarget-root.poly)*0.08

            // ── Harmonic ratio simplicity
            // For each pair of held notes compute 2^(semitones/12).
            // Measure how close this is to any ratio p/q with p,q <= 8.
            // Average over all pairs. Single note → hold current, decay toward 0.5.
            if(activeNotes.length>=2){
                var ratioSum=0, ratioCount=0
                for(var ra=0;ra<activeNotes.length-1;ra++){
                    for(var rb=ra+1;rb<activeNotes.length;rb++){
                        var semi=Math.abs(activeNotes[rb]-activeNotes[ra])%12
                        // Known simplicity per semitone class (0=unison,1=m2,...,11=M7)
                        // Derived from limit-5 harmonic series rationality:
                        // unison=1.0, octave=1.0, P5=0.9, P4=0.85, M3=0.75, m3=0.7,
                        // M6=0.65, m6=0.6, M2=0.45, m7=0.4, M7=0.2, tritone=0.05
                        var simpl=[1.0,0.2,0.45,0.7,0.75,0.65,0.05,0.9,0.6,0.4,0.35,0.2]
                        ratioSum+=simpl[semi]; ratioCount++
                    }
                }
                var ratioTarget=ratioSum/ratioCount
                root.ratio+=(ratioTarget-root.ratio)*0.03
            } else {
                // Single note or silence: decay toward 0.5 (neutral) slowly
                root.ratio+=(0.5-root.ratio)*0.01
            }

            // Melody decays toward 0.5 (neutral) when no new notes arrive
            root.melody+=(0.5-root.melody)*0.008

            var activeStr=activeNotes.join(",")
            webView.runJavaScript(
                "setParams("+root.attractorMode+","+
                root.chaos.toFixed(4)+","+root.tension.toFixed(4)+","+
                totalRate.toFixed(3)+","+bW.toFixed(3)+","+mW.toFixed(3)+","+
                tW.toFixed(3)+","+root.colourMode+",'"+activeStr+"',"+
                root.ratio.toFixed(4)+","+root.poly.toFixed(4)+","+root.melody.toFixed(4)+")")
        }
    }

    // Settings button
    Rectangle {
        id:settingsBtn; anchors.top:parent.top; anchors.right:parent.right; anchors.margins:12
        width:36;height:36;radius:18; z:10; visible: !root.suppressNonVital
        color:root.settingsOpen?Qt.rgba(1,1,1,0.18):Qt.rgba(1,1,1,0.07)
        border.color:Qt.rgba(1,1,1,0.15)
        Text{anchors.centerIn:parent;text:"⚙";color:"white";font.pixelSize:16}
        MouseArea{anchors.fill:parent;onClicked:root.settingsOpen=!root.settingsOpen}
    }

    // Settings panel
    Rectangle {
        anchors.top:settingsBtn.bottom; anchors.right:parent.right
        anchors.topMargin:6; anchors.rightMargin:12
        width:210; height:panelCol.height+24; radius:12; z:10
        color:Qt.rgba(0,0,0,0.88); border.color:Qt.rgba(1,1,1,0.1)
        visible:root.settingsOpen
        Column {
            id:panelCol; anchors.top:parent.top; anchors.left:parent.left
            anchors.margins:14; spacing:9; width:parent.width-28

            Text{text:"COLOUR MODE";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
            Rectangle{width:parent.width;height:28;radius:7
                color:root.colourMode<0.5?"#0d2a1a":Qt.rgba(1,1,1,0.05)
                border.color:root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.1)
                Text{anchors.centerIn:parent;text:"✦ HIGHLIGHT"
                     color:root.colourMode<0.5?"#33ffbb":Qt.rgba(1,1,1,0.3);font.pixelSize:10;font.family:"Courier New"}
                MouseArea{anchors.fill:parent;onClicked:root.colourMode=0.0}}
            Rectangle{width:parent.width;height:28;radius:7
                color:root.colourMode>0.5?"#0d2a1a":Qt.rgba(1,1,1,0.05)
                border.color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.1)
                Text{anchors.centerIn:parent;text:"◆ GHOST"
                     color:root.colourMode>0.5?"#33ffbb":Qt.rgba(1,1,1,0.3);font.pixelSize:10;font.family:"Courier New"}
                MouseArea{anchors.fill:parent;onClicked:root.colourMode=1.0}}


            Text{text:"PARTICLES";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
            Row{spacing:8
                Slider{id:pSlider;from:0;to:5;stepSize:1;value:1;width:130
                    onMoved:{
                        var sz=[64,128,256,512,768,1024][Math.round(value)]
                        if(root.webReady) webView.runJavaScript("setSize("+sz+")")
                    }}
                Text{text:["4K","16K","65K","262K","590K","1M"][Math.round(pSlider.value)]
                     color:"#33ffbb";font.pixelSize:10;anchors.verticalCenter:parent.verticalCenter}}

            Text{text:"ATTRACTOR";color:Qt.rgba(1,1,1,0.4);font.pixelSize:9;font.family:"Courier New"}
            Repeater{model:root.attractorNames.length
                Rectangle{required property int index;width:panelCol.width;height:24;radius:5
                    property bool sel:root.attractorMode===index
                    color:sel?"#0d2a1a":Qt.rgba(1,1,1,0.04);border.color:sel?"#33ffbb":Qt.rgba(1,1,1,0.06)
                    Text{anchors.centerIn:parent;text:root.attractorNames[index]
                         color:sel?"#33ffbb":Qt.rgba(1,1,1,0.3);font.pixelSize:9;font.family:"Courier New"}
                    MouseArea{anchors.fill:parent;onClicked:root.attractorMode=index}}}

            Text{text:"ch:"+root.chaos.toFixed(2)+" te:"+root.tension.toFixed(2)
                +"\nrt:"+root.ratio.toFixed(2)+" po:"+root.poly.toFixed(2)+" me:"+root.melody.toFixed(2)
                color:Qt.rgba(1,1,1,0.22);font.pixelSize:9;font.family:"Courier New"}
        }
    }

    Text{anchors.top:parent.top;anchors.left:parent.left;anchors.margins:10; z:10
        color:Qt.rgba(1,1,1,0.3);font.pixelSize:9;font.family:"Courier New"
        text:root.attractorNames[root.attractorMode]}

    Rectangle{id:popup;anchors.centerIn:parent;width:420;height:Math.min(popupText.implicitHeight+80,parent.height*0.8);radius:16; z:999
        color:Qt.rgba(0,0,0,0.92);border.color:Qt.rgba(1,1,1,0.12);visible:!root.suppressNonVital
        Column{anchors.centerIn:parent;spacing:14;width:parent.width-48
            ScrollView{
                width:parent.width;height:Math.min(popupText.implicitHeight,popup.height-80)
                ScrollBar.horizontal.policy:ScrollBar.AlwaysOff
                ScrollBar.vertical.policy:ScrollBar.AsNeeded
                clip:true
                Text{id:popupText;width:372
                    text:"Attractors are of the prettiest mathematical kind, one could einfach stare at them endlessly.\nUnd doch zieht mich keiner von den so sehr an wie du, Schätzchen\nUpdate Notes:\n1)Fix colours in Highlight mode (dense areas turn white)\n2)Fix colours in Only mode (mainly white again)\n3)Fix Number Animation total time\n4)Many more, but i can't list them all, it's not production ready"
                    color:Qt.rgba(1,1,1,0.75);font.pixelSize:12;font.family:"Courier New"
                    wrapMode:Text.WordWrap;horizontalAlignment:Text.AlignHCenter}}
            Rectangle{anchors.horizontalCenter:parent.horizontalCenter;width:80;height:28;radius:14
                color:okma.containsMouse?"#1a4a2a":"#0d2a1a";border.color:"#33ffbb"
                Behavior on color{ColorAnimation{duration:80}}
                Text{anchors.centerIn:parent;text:"OK ✓";color:"#33ffbb";font.pixelSize:11;font.family:"Courier New"}
                MouseArea{id:okma;anchors.fill:parent;hoverEnabled:true;onClicked:popup.visible=false}}
        }
    }

    WebEngineView {
        id:webView; anchors.fill:parent; backgroundColor:"black"
        onJavaScriptConsoleMessage:(lvl,msg,line,src)=>{ console.log("JS["+line+"]:"+msg) }
        onLoadingChanged:(req)=>{
            if(req.status===WebEngineView.LoadSucceededStatus){ root.webReady=true }
        }
        Component.onCompleted: loadHtml(root.html,"")
    }

    property string html: ""
    Component.onCompleted: {
        var h=[]
        h.push("<!DOCTYPE html><html><head>")
        h.push("<style>body{margin:0;overflow:hidden;background:#000}</style>")
        h.push("</head><body>")
        h.push("<script src='https://cdnjs.cloudflare.com/ajax/libs/three.js/r128/three.min.js'><\/script>")
        h.push("<script>")
        h.push("window.addEventListener('load',function(){")
        h.push("if(typeof THREE==='undefined'){document.body.innerHTML='<p style=color:red>THREE missing</p>';return;}")

        h.push("var SZ=128;")
        h.push("var scene=new THREE.Scene();")
        h.push("var camera=new THREE.PerspectiveCamera(60,innerWidth/innerHeight,0.1,2000);")
        h.push("camera.position.z=60;")
        h.push("var targetCamZ=60,lastMeasure=0;")
        h.push("var radiusWindow=[];var RADIUS_WINDOW=30;")

        h.push("var renderer=new THREE.WebGLRenderer({antialias:false});")
        h.push("renderer.setPixelRatio(1);renderer.setSize(innerWidth,innerHeight);")
        h.push("document.body.appendChild(renderer.domElement);")
        h.push("var gl=renderer.getContext();")
        h.push("gl.getExtension('OES_texture_float');")
        h.push("gl.getExtension('OES_texture_float_linear');")

        h.push("var rtParams={type:THREE.FloatType,format:THREE.RGBAFormat,minFilter:THREE.NearestFilter,magFilter:THREE.NearestFilter,depthBuffer:false,stencilBuffer:false};")
        h.push("var rtA=new THREE.WebGLRenderTarget(SZ,SZ,rtParams);")
        h.push("var rtB=new THREE.WebGLRenderTarget(SZ,SZ,rtParams);")
        h.push("var current=rtA,next=rtB;")
        h.push("var blitCam=new THREE.OrthographicCamera(-1,1,1,-1,0,1);")
        h.push("var blitScene=new THREE.Scene();")
        h.push("var blitMat=new THREE.ShaderMaterial({uniforms:{tex:{value:null}},")
        h.push("  vertexShader:'varying vec2 vUv;void main(){vUv=uv;gl_Position=vec4(position.xy,0.0,1.0);}',")
        h.push("  fragmentShader:'precision highp float;uniform sampler2D tex;varying vec2 vUv;void main(){gl_FragColor=texture2D(tex,vUv);}' });")
        h.push("blitScene.add(new THREE.Mesh(new THREE.PlaneGeometry(2,2),blitMat));")
        h.push("function doBlit(tex,rt){blitMat.uniforms.tex.value=tex;renderer.setRenderTarget(rt);renderer.render(blitScene,blitCam);renderer.setRenderTarget(null);}")

        h.push("var seeds=[")
        h.push("  [0.1,0,10,1.5],")   // 0  Lorenz
        h.push("  [1,1,1,1.5],")       // 1  Thomas
        h.push("  [1,1,1,1.5],")       // 2  Halvorsen
        h.push("  [0.6,0,0,0.5],")     // 3  Aizawa
        h.push("  [0.1,0,0,1.5],")     // 4  Burke-Shaw
        h.push("  [1,1,1,1.2],")       // 5  Dadras
        h.push("  [0.5,0.5,0.5,0.1],") // 6  Sprott-C
        h.push("  [0.1,0.1,0.3,0.05],")// 7  Rabin-Fab
        h.push("  [0.1,0,15,1.5],")    // 8  Chen
        h.push("  [0,0,15,2.0],")      // 9  Dequan-Li
        h.push("  [0,1,0,0.5],")       // 10 Nose-Hoover
        h.push("  [0,0,0,0.3],")       // 11 Hadley
        h.push("  [0.349,0,-0.16,0.2]")// 12 Newton-Leipnik
        h.push("];")

        h.push("function buildInit(mode,sz){")
        h.push("  var s=seeds[mode]||seeds[0],a=new Float32Array(sz*sz*4);")
        h.push("  for(var i=0;i<sz*sz;i++){")
        h.push("    a[i*4  ]=(Math.random()-0.5)*s[3]+s[0];")
        h.push("    a[i*4+1]=(Math.random()-0.5)*s[3]+s[1];")
        h.push("    a[i*4+2]=(Math.random()-0.5)*s[3]+s[2];")
        h.push("    a[i*4+3]=1.0;")
        h.push("  }")
        h.push("  var t=new THREE.DataTexture(a,sz,sz,THREE.RGBAFormat,THREE.FloatType);")
        h.push("  t.needsUpdate=true;return t;")
        h.push("}")

        // ── Update shader — now with uRatio, uPoly, uMelody
        h.push("var updateMat=new THREE.ShaderMaterial({")
        h.push("  uniforms:{")
        h.push("    texPos:{value:null},uMode:{value:0},")
        h.push("    uChaos:{value:0.5},uTension:{value:0.0},uDt:{value:0.009},")
        h.push("    uRx:{value:0.1},uRy:{value:0.0},uRz:{value:8.0},uRsp:{value:0.5},")
        h.push("    uRatio:{value:0.5},uPoly:{value:0.0},uMelody:{value:0.5}"),
        h.push("  },")
        h.push("  vertexShader:'varying vec2 vUv;void main(){vUv=uv;gl_Position=vec4(position.xy,0.0,1.0);}',")
        h.push("  fragmentShader:[")
        h.push("    'precision highp float;',")
        h.push("    'uniform sampler2D texPos;',")
        h.push("    'uniform int uMode;',")
        h.push("    'uniform float uChaos,uTension,uDt,uRx,uRy,uRz,uRsp;',")
        h.push("    'uniform float uRatio,uPoly,uMelody;',")
        h.push("    'varying vec2 vUv;',")

        h.push("    'vec3 deriv(vec3 p){',")
        h.push("    '  float x=p.x,y=p.y,z=p.z;',")
        h.push("    '  float ch=uChaos,te=uTension,ra=uRatio,po=uPoly,me=uMelody;',")

        // ── 0 LORENZ
        // chaos→ρ (14–35): pitch centroid drives bifurcation — high notes = full chaos
        // tension→σ (8–12): dissonance drives inter-lobe rotation speed
        // poly→β (1.5–4.0): dense chords compress/expand z-lobes
        h.push("    '  if(uMode==0){',")
        h.push("    '    float lRho=14.0+ch*21.0;',")
        h.push("    '    float lSig=8.0+te*4.0;',")
        h.push("    '    float lBeta=1.5+po*2.5;',")
        h.push("    '    return vec3(lSig*(y-x), x*(lRho-z)-y, x*y-lBeta*z);',")
        h.push("    '  }',")

        // ── 1 THOMAS
        // chaos→b (0.05–0.15): damping, high pitch = more labyrinthine
        // ratio→symmetry break: simple ratios = symmetric, irrational = asymmetric phase shift
        // melody→z drift: ascending melody adds a gentle upward drift to dz
        h.push("    '  if(uMode==1){',")
        h.push("    '    float tB=0.15-ch*0.1;',")
        h.push("    '    float tPhase=te*(1.0-ra)*0.45;',")  // dissonance+irrationality breaks cubic symmetry
        h.push("    '    float tDrift=(me-0.5)*0.3;',")       // melody lifts or sinks z
        h.push("    '    return vec3(sin(y+tPhase)-tB*x, sin(z+tPhase)-tB*y, sin(x)-tB*z+tDrift);',")
        h.push("    '  }',")

        // ── 2 HALVORSEN
        // chaos→a (1.30–1.89): damping
        // tension→cross-coupling (3.0–5.5): dissonance tightens dimensional coupling
        // ratio→quadratic coupling (0.7–1.3): irrational ratios amplify nonlinear cross-terms
        h.push("    '  if(uMode==2){',")
        h.push("    '    float hA=1.89-ch*0.59;',")
        h.push("    '    float hC=3.0+te*2.5;',")             // was fixed 4.0
        h.push("    '    float hQ=0.7+ra*0.6;',")             // was fixed 1.0 on y*y etc
        h.push("    '    return vec3(-hA*x-hC*y-hC*z-hQ*y*y, -hA*y-hC*z-hC*x-hQ*z*z, -hA*z-hC*x-hC*y-hQ*x*x);',")
        h.push("    '  }',")

        // ── 3 AIZAWA (Langford)
        // chaos→e (0.25–0.45): torus deformation
        // tension→f (0.10–0.25): z-twist asymmetry
        // poly→b (0.55–0.85): torus tube radius — more notes = fatter torus
        // melody→c (0.45–0.75): z-offset lifts/sinks torus along axis
        h.push("    '  if(uMode==3){',")
        h.push("    '    float aE=0.25+ch*0.2;',")
        h.push("    '    float aF=0.1+te*0.15;',")
        h.push("    '    float aB=0.55+po*0.30;',")           // was fixed 0.7
        h.push("    '    float aC=0.45+me*0.30;',")           // was fixed 0.6
        h.push("    '    return vec3((z-aB)*x-3.5*y, 3.5*x+(z-aB)*y, aC+0.95*z-z*z*z/3.0-(x*x+y*y)*(1.0+aE*z)+aF*z*x*x*x);',")
        h.push("    '  }',")

        // ── 4 BURKE-SHAW
        // chaos→s (10–15): scale/speed
        // tension→v (3.5–5.5): z-offset, range now meaningful
        // ratio→y-damping (0.6–1.4): simple ratios reduce y-damping, more expansive shape
        h.push("    '  if(uMode==4){',")
        h.push("    '    float bS=10.0+ch*5.0;',")
        h.push("    '    float bV=3.5+te*2.0;',")             // was 4.1+te*0.3 (tiny range)
        h.push("    '    float bD=0.6+ra*0.8;',")             // was fixed 1.0 in -y term
        h.push("    '    return vec3(-bS*(x+y), -bD*y-bS*x*z, bS*x*y+bV);',")
        h.push("    '  }',")

        // ── 5 DADRAS
        // tension→p (2.5–3.5): x-damping
        // chaos→e (1.5–2.5): z-damping
        // ratio→q (1.5–4.0): yz coupling in dx — simple ratios = tighter yz link
        // poly→r (7.0–12.0): y self-amplification — more notes = stronger y-growth
        h.push("    '  if(uMode==5){',")
        h.push("    '    float dP=2.5+te*1.0;',")
        h.push("    '    float dE=1.5+ch*1.0;',")
        h.push("    '    float dQ=1.5+ra*2.5;',")             // was fixed 2.7
        h.push("    '    float dR=7.0+po*5.0;',")             // was fixed 9.0
        h.push("    '    return vec3(y-dP*x+dQ*y*z, dR*y-x*z+z, 1.7*x*y-dE*z);',")
        h.push("    '  }',")

        // ── 6 SPROTT-C
        // chaos→dz constant (1.0–1.4)
        // tension→xy coupling scale (1.0–1.3)
        // ratio→yz coupling in dx (0.6–1.6): simple ratios amplify yz nonlinearity
        // melody→signed x offset in dy (small asymmetry)
        h.push("    '  if(uMode==6){',")
        h.push("    '    float scYZ=0.6+ra*1.0;',")           // was fixed 1.0 (implicit)
        h.push("    '    float scMe=(me-0.5)*0.2;',")          // melodic asymmetry in y
        h.push("    '    return vec3(scYZ*y*z, x-y+scMe, (1.0+ch*0.4)-x*y*(1.0+te*0.3));',")
        h.push("    '  }',")

        // ── 7 RABIN-FAB
        // chaos→γ (0.1–0.3): self-amplification
        // tension→α (0.1–0.2): z-damping
        // poly→z coupling scale (0.8–1.4): more notes = stronger z-x-y interaction
        h.push("    '  if(uMode==7){',")
        h.push("    '    float rfG=0.1+ch*0.2;',")
        h.push("    '    float rfA=0.1+te*0.1;',")
        h.push("    '    float rfZ=0.8+po*0.6;',")            // was fixed 1.0 on z-1 and 3z+1 terms
        h.push("    '    return vec3(y*(rfZ*z-1.0+x*x)+rfG*x, x*(3.0*rfZ*z+1.0-x*x)+rfG*y, -2.0*z*(rfA+x*y));',")
        h.push("    '  }',")

        // ── 8 CHEN
        // chaos→b (3–5): z-damping
        // tension→c (28–35): bifurcation parameter
        // poly→σ (28–42): inter-lobe coupling — more notes = stronger coupling
        // melody→signed lobe asymmetry: ascending adds +me*3*x to dy
        h.push("    '  if(uMode==8){',")
        h.push("    '    float cnB=3.0+ch*2.0;',")
        h.push("    '    float cnC=28.0+te*7.0;',")
        h.push("    '    float cnS=28.0+po*14.0;',")          // was fixed 35.0
        h.push("    '    float cnM=(me-0.5)*4.0;',")          // melodic lobe asymmetry
        h.push("    '    return vec3(cnS*(y-x), (cnC-cnS)*x-x*z+cnC*y+cnM*x, x*y-cnB*z);',")
        h.push("    '  }',")

        // ── 9 DEQUAN-LI
        // chaos→a (35–45): wing spread
        // tension→c (-8 to -12): z-damping (negative required)
        // ratio→d (0.08–0.28): xz coupling — simple ratios strengthen xz link
        // poly→e (0.4–0.9): x² damping
        // melody→k (16–24): x-to-y transfer coefficient
        h.push("    '  if(uMode==9){',")
        h.push("    '    float dlA=35.0+ch*10.0;',")
        h.push("    '    float dlC=-8.0-te*4.0;',")
        h.push("    '    float dlD=0.08+ra*0.20;',")          // was fixed 0.16
        h.push("    '    float dlE=0.4+po*0.5;',")            // was fixed 0.65
        h.push("    '    float dlK=16.0+me*8.0;',")           // was fixed 20.0 (me 0-1 → 16-24)
        h.push("    '    return vec3(dlA*(y-x)+dlD*x*z, dlK*x+55.0*y-x*z, dlC*z+x*y-dlE*x*x);',")
        h.push("    '  }',")

        // ── 10 NOSE-HOOVER
        // chaos→a (1.0–3.5): energy injection
        // tension→b (0–0.8): dissipation (canonical=0, consonance preserves torus)
        // ratio→yz coupling (0.6–1.6): simple ratios keep canonical yz=1.0 value;
        //   irrational ratios deform the conservative orbit
        h.push("    '  if(uMode==10){',")
        h.push("    '    float nhA=1.0+ch*2.5;',")
        h.push("    '    float nhB=te*0.8;',")
        h.push("    '    float nhYZ=0.6+ra*1.0;',")           // was fixed 1.0
        h.push("    '    return vec3(y, -x+nhYZ*y*z, nhA*(1.0-y*y)-nhB*z);',")
        h.push("    '  }',")

        // ── 11 HADLEY
        // chaos→f (6–10): atmospheric forcing (energy input)
        // tension→b (3–5): rotation coupling
        // poly→a (0.1–0.35): x-damping — more voices = more atmospheric drag
        // melody→g (0.5–1.5): mean flow offset — ascending = stronger mean circulation
        h.push("    '  if(uMode==11){',")
        h.push("    '    float hdF=6.0+ch*4.0;',")
        h.push("    '    float hdB=3.0+te*2.0;',")
        h.push("    '    float hdA=0.1+po*0.25;',")           // was fixed 0.2
        h.push("    '    float hdG=0.5+me*1.0;',")            // was fixed 1.0
        h.push("    '    return vec3(-y*y-z*z-hdA*x+hdA*hdF, x*y-hdB*x*z-y+hdG, hdB*x*y+x*z-z);',")
        h.push("    '  }',")

        // ── 12 NEWTON-LEIPNIK
        // chaos→a (0.3–0.6): x-damping / lobe separation
        // tension→b (0.1–0.25): z-growth rate
        // ratio→yz coupling in dx (6–14): simple ratios = calmer yz link
        // poly→y-damping in dy (0.2–0.6): more notes = more y-damping
        // melody→xz coupling in dy (3.5–6.5): ascending melody stretches xz connection
        h.push("    '  if(uMode==12){',")
        h.push("    '    float nlA=0.3+ch*0.3;',")
        h.push("    '    float nlB=0.1+te*0.15;',")
        h.push("    '    float nlYZ=6.0+ra*8.0;',")           // was fixed 10.0
        h.push("    '    float nlYD=0.2+po*0.4;',")           // was fixed 0.4
        h.push("    '    float nlXZ=3.5+me*3.0;',")           // was fixed 5.0
        h.push("    '    return vec3(-nlA*x+y+nlYZ*y*z, -x-nlYD*y+nlXZ*x*z, nlB*z-5.0*x*y);',")
        h.push("    '  }',")

        h.push("    '  return vec3(0.0);',")
        h.push("    '}',")

        h.push("    'void main(){',")
        h.push("    '  vec3 pos=texture2D(texPos,vUv).rgb;',")
        h.push("    '  vec3 np=pos+deriv(pos)*uDt;',")
        h.push("    '  if(length(np)>120.0||isnan(np.x)||isnan(np.y)||isnan(np.z)){',")
        h.push("    '    float sx=vUv.x*127.3+vUv.y*311.7;',")
        h.push("    '    np=vec3(uRx+sin(sx)*uRsp,uRy+cos(sx)*uRsp,uRz+sin(sx*2.1)*uRsp);',")
        h.push("    '  }',")
        h.push("    '  gl_FragColor=vec4(np,1.0);',")
        h.push("    '}'")
        h.push("  ].join('\\n')")
        h.push("});")
        h.push("var updateScene=new THREE.Scene();")
        h.push("updateScene.add(new THREE.Mesh(new THREE.PlaneGeometry(2,2),updateMat));")

        // ── Note texture
        h.push("var noteTexData=new Uint8Array(88*4);")
        h.push("var noteTex=new THREE.DataTexture(noteTexData,88,1,THREE.RGBAFormat,THREE.UnsignedByteType);")
        h.push("noteTex.magFilter=THREE.NearestFilter;noteTex.minFilter=THREE.NearestFilter;noteTex.needsUpdate=true;")

        // ── Points shader (unchanged)
        h.push("var pointsMat=new THREE.ShaderMaterial({")
        h.push("  uniforms:{texPos:{value:null},uScale:{value:1.0},uBrightness:{value:0.8},uColourMode:{value:0.0},uNoteTex:{value:noteTex},uSZ:{value:128.0}},")
        h.push("  vertexShader:[")
        h.push("    'precision highp float;',")
        h.push("    'uniform sampler2D texPos;',")
        h.push("    'uniform float uScale,uSZ;',")
        h.push("    'varying float vNoteIdx;',")
        h.push("    'void main(){',")
        h.push("    '  vec3 p=texture2D(texPos,uv).rgb*uScale;',")
        h.push("    '  float pid=floor(uv.y*uSZ)*uSZ+floor(uv.x*uSZ);',")
        h.push("    '  vNoteIdx=mod(pid,88.0);',")
        h.push("    '  gl_PointSize=1.5;',")
        h.push("    '  gl_Position=projectionMatrix*modelViewMatrix*vec4(p,1.0);',")
        h.push("    '}'")
        h.push("  ].join('\\n'),")
        h.push("  fragmentShader:[")
        h.push("    'precision highp float;',")
        h.push("    'varying float vNoteIdx;',")
        h.push("    'uniform float uBrightness,uColourMode;',")
        h.push("    'uniform sampler2D uNoteTex;',")
        h.push("    'vec3 hsv2rgb(float h,float s,float v){',")
        h.push("    '  vec4 K=vec4(1.0,2.0/3.0,1.0/3.0,3.0);',")
        h.push("    '  vec3 q=abs(fract(vec3(h)+K.xyz)*6.0-K.www);',")
        h.push("    '  return v*mix(K.xxx,clamp(q-K.xxx,0.0,1.0),s);',")
        h.push("    '}',")
        h.push("    'void main(){',")
        h.push("    '  float nIdx=vNoteIdx;',")
        h.push("    '  float tc=(nIdx+0.5)/88.0;',")
        h.push("    '  float act=texture2D(uNoteTex,vec2(tc,0.5)).r;',")
        h.push("    '  vec3 hueCol=hsv2rgb(nIdx/88.0,0.85,uBrightness);',")
        h.push("    '  vec3 outC;',")
        h.push("    '  if(uColourMode<0.5){',")
        h.push("    '    outC=hueCol*(act>0.5?2.5:1.0);',")
        h.push("    '  }else{',")
        h.push("    '    vec3 ghostCol=vec3(0.18);',")
        h.push("    '    outC=(act>0.5)?hueCol*2.5:ghostCol;',")
        h.push("    '  }',")
        h.push("    '  gl_FragColor=vec4(outC,0.8);',")
        h.push("    '}'")
        h.push("  ].join('\\n'),")
        h.push("  blending:THREE.AdditiveBlending,depthTest:false,depthWrite:false,transparent:true")
        h.push("});")

        // ── Geometry
        h.push("function buildGeo(sz){")
        h.push("  var n=sz*sz,uv2=new Float32Array(n*2);")
        h.push("  for(var i=0;i<n;i++){uv2[i*2]=((i%sz)+0.5)/sz;uv2[i*2+1]=(Math.floor(i/sz)+0.5)/sz;}")
        h.push("  var g=new THREE.BufferGeometry();")
        h.push("  g.setAttribute('position',new THREE.BufferAttribute(new Float32Array(n*3),3));")
        h.push("  g.setAttribute('uv',new THREE.BufferAttribute(uv2,2));")
        h.push("  return g;")
        h.push("}")
        h.push("var points=new THREE.Points(buildGeo(SZ),pointsMat);")
        h.push("var group=new THREE.Group();group.add(points);scene.add(group);")

        h.push("var dts=    [0.009, 0.10,  0.055, 0.035, 0.006, 0.045, 0.06,  0.035, 0.006, 0.001, 0.05,  0.02,  0.04 ];")
        h.push("var scales= [0.75,  4.0,   3.5,   6.0,   1.1,   2.5,   22.0,  18.0,  0.55,  0.35,  8.0,   12.0,  14.0 ];")
        h.push("var initCamZ=[48,   80,    70,    35,    55,    65,    85,    65,    65,    70,    70,    65,    60   ];")
        h.push("var warmups= [200,  300,   300,   1200,  200,   300,   600,   600,   200,   400,   400,   300,   500  ];")

        h.push("var curMode=0,curRate=0,axisX=0,axisY=1,axisZ=0,spinAngle=0;")
        h.push("var momentum=0.0;")
        h.push("var MOMENTUM_DECAY=0.992;")
        h.push("var MOMENTUM_MAX=0.028;")
        h.push("var MOMENTUM_PUSH=0.0008;")

        h.push("function resetToMode(mode,sz){")
        h.push("  sz=sz||SZ;")
        h.push("  var init=buildInit(mode,sz);")
        h.push("  doBlit(init,rtA);doBlit(init,rtB);")
        h.push("  current=rtA;next=rtB;")
        h.push("  updateMat.uniforms.uMode.value=mode;")
        h.push("  var rc=seeds[mode]||seeds[0];")
        h.push("  updateMat.uniforms.uRx.value=rc[0];")
        h.push("  updateMat.uniforms.uRy.value=rc[1];")
        h.push("  updateMat.uniforms.uRz.value=rc[2];")
        h.push("  updateMat.uniforms.uRsp.value=Math.max(Math.min(rc[3]*0.4,0.4),0.03);")
        h.push("  updateMat.uniforms.uDt.value=dts[mode]||0.009;")
        h.push("  var seedRadius=(initCamZ[mode]||60)/2.4;")
        h.push("  radiusWindow=[];")
        h.push("  for(var wi=0;wi<RADIUS_WINDOW;wi++) radiusWindow.push(seedRadius);")
        h.push("  targetCamZ=initCamZ[mode]||60;")
        h.push("  camera.position.z=targetCamZ;")
        h.push("  var nw=warmups[mode]||200;")
        h.push("  function runN(n){for(var w=0;w<n;w++){")
        h.push("    updateMat.uniforms.texPos.value=current.texture;")
        h.push("    renderer.setRenderTarget(next);renderer.render(updateScene,blitCam);")
        h.push("    renderer.setRenderTarget(null);")
        h.push("    var t2=current;current=next;next=t2;")
        h.push("  }}")
        h.push("  runN(Math.min(nw,150));")
        h.push("  var rem=nw-150;")
        h.push("  function doMore(){if(rem<=0)return;runN(50);rem-=50;setTimeout(doMore,0);}")
        h.push("  if(rem>0)setTimeout(doMore,0);")
        h.push("}")

        h.push("window.resetParticles=function(mode){")
        h.push("  curMode=mode;")
        h.push("  momentum=0.0;")
        h.push("  resetToMode(mode,SZ);")
        h.push("};")

        h.push("window.setSize=function(sz){")
        h.push("  SZ=sz;rtA.dispose();rtB.dispose();")
        h.push("  rtA=new THREE.WebGLRenderTarget(sz,sz,rtParams);")
        h.push("  rtB=new THREE.WebGLRenderTarget(sz,sz,rtParams);")
        h.push("  current=rtA;next=rtB;")
        h.push("  group.remove(points);")
        h.push("  points=new THREE.Points(buildGeo(sz),pointsMat);")
        h.push("  group.add(points);")
        h.push("  pointsMat.uniforms.uSZ.value=sz;")
        h.push("  resetToMode(curMode,sz);")
        h.push("};")

        // setParams now receives ratio, poly, melody as extra args
        h.push("window.setParams=function(mode,chaos,tension,rate,bass,mid,treble,colMode,activeStr,ratio,poly,melody){")
        h.push("  curMode=parseInt(mode);curRate=parseFloat(rate);")
        h.push("  updateMat.uniforms.uMode.value=parseInt(mode);")
        h.push("  updateMat.uniforms.uChaos.value=parseFloat(chaos);")
        h.push("  updateMat.uniforms.uTension.value=parseFloat(tension);")
        h.push("  updateMat.uniforms.uRatio.value=parseFloat(ratio);")
        h.push("  updateMat.uniforms.uPoly.value=parseFloat(poly);")
        h.push("  updateMat.uniforms.uMelody.value=parseFloat(melody);")
        h.push("  updateMat.uniforms.uDt.value=dts[parseInt(mode)]||0.009;")
        h.push("  pointsMat.uniforms.uColourMode.value=parseFloat(colMode);")
        h.push("  pointsMat.uniforms.uBrightness.value=0.65+parseFloat(rate)*0.012;")
        h.push("  var an=activeStr?activeStr.split(',').filter(function(s){return s!='';}).map(Number):[];")
        h.push("  for(var i=0;i<88;i++)noteTexData[i*4]=0;")
        h.push("  for(var j=0;j<an.length;j++){var nv=an[j];if(nv>=0&&nv<88)noteTexData[nv*4]=255;}")
        h.push("  noteTex.needsUpdate=true;")
        h.push("  var bv=parseFloat(bass),mv=parseFloat(mid),tv=parseFloat(treble);")
        h.push("  var tot=bv+mv+tv+0.001;")
        h.push("  axisX+=(bv/tot-axisX)*0.08;")
        h.push("  axisY+=(tv/tot-axisY)*0.08;")
        h.push("  axisZ+=(mv/tot-axisZ)*0.08;")
        h.push("};")

        h.push("resetToMode(0,SZ);")

        h.push("function measureRadius(){")
        h.push("  var step=Math.max(1,Math.floor(SZ/4));")
        h.push("  var xs=[step,step*2,step*3,step,step*2,step*3,step,step*2,")
        h.push("          step*3,step,step*2,step*3,step,step*2,step*3,step*2];")
        h.push("  var ys=[step,step,step,step*2,step*2,step*2,step*3,step*3,")
        h.push("          step*3,step*2,step*3,step,step*3,step,step*2,step*2];")
        h.push("  var radii=[];")
        h.push("  for(var si=0;si<xs.length;si++){")
        h.push("    var px=Math.min(xs[si],SZ-1),py=Math.min(ys[si],SZ-1);")
        h.push("    var buf=new Float32Array(4);")
        h.push("    try{renderer.readRenderTargetPixels(current,px,py,1,1,buf);}catch(e){continue;}")
        h.push("    var rr=Math.sqrt(buf[0]*buf[0]+buf[1]*buf[1]+buf[2]*buf[2]);")
        h.push("    if(rr>0.01&&rr<200.0)radii.push(rr);")
        h.push("  }")
        h.push("  if(radii.length===0)return -1;")
        h.push("  radii.sort(function(a,b){return a-b;});")
        h.push("  return radii[Math.floor(radii.length*0.85)];")
        h.push("}")

        h.push("function animate(){")
        h.push("  requestAnimationFrame(animate);")
        h.push("  updateMat.uniforms.texPos.value=current.texture;")
        h.push("  renderer.setRenderTarget(next);renderer.render(updateScene,blitCam);renderer.setRenderTarget(null);")
        h.push("  var tmp=current;current=next;next=tmp;")
        h.push("  var push=Math.min(curRate,15.0)*MOMENTUM_PUSH;")
        h.push("  momentum=Math.min(momentum+push,MOMENTUM_MAX);")
        h.push("  momentum*=MOMENTUM_DECAY;")
        h.push("  spinAngle+=momentum;")
        h.push("  var ax=axisX,ay=axisY,az=axisZ,len=Math.sqrt(ax*ax+ay*ay+az*az);")
        h.push("  if(len<0.001){ay=1.0;}else{ax/=len;ay/=len;az/=len;}")
        h.push("  var c=Math.cos(spinAngle),s=Math.sin(spinAngle),t=1.0-c;")
        h.push("  group.setRotationFromMatrix(new THREE.Matrix4().set(")
        h.push("    t*ax*ax+c,    t*ax*ay-s*az, t*ax*az+s*ay, 0,")
        h.push("    t*ax*ay+s*az, t*ay*ay+c,    t*ay*az-s*ax, 0,")
        h.push("    t*ax*az-s*ay, t*ay*az+s*ax, t*az*az+c,    0,")
        h.push("    0,0,0,1));")
        h.push("  var sc=scales[curMode]||1.0;")
        h.push("  pointsMat.uniforms.texPos.value=current.texture;")
        h.push("  pointsMat.uniforms.uScale.value=sc;")
        h.push("  var now=Date.now();")
        h.push("  if(now-lastMeasure>500){")
        h.push("    lastMeasure=now;")
        h.push("    var r85=measureRadius();")
        h.push("    if(r85>0){")
        h.push("      var worldR=r85*sc;")
        h.push("      radiusWindow.push(worldR);")
        h.push("      if(radiusWindow.length>RADIUS_WINDOW) radiusWindow.shift();")
        h.push("      var maxR=0;")
        h.push("      for(var ri=0;ri<radiusWindow.length;ri++) if(radiusWindow[ri]>maxR) maxR=radiusWindow[ri];")
        h.push("      var desiredZ=Math.max(maxR*2.6,10.0);")
        h.push("      targetCamZ=targetCamZ*0.99+desiredZ*0.01;")
        h.push("    }")
        h.push("  }")
        h.push("  camera.position.z=targetCamZ;")
        h.push("  renderer.render(scene,camera);")
        h.push("}")
        h.push("animate();")

        h.push("window.addEventListener('resize',function(){")
        h.push("  camera.aspect=innerWidth/innerHeight;")
        h.push("  camera.updateProjectionMatrix();")
        h.push("  renderer.setSize(innerWidth,innerHeight);")
        h.push("});")
        h.push("});")
        h.push("<\/script>")
        h.push("</body></html>")
        root.html = h.join("\n")
    }
}


