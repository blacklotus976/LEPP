<div align="center">

<div align="center">

<br>

<!-- 🎬 YouTube Thumbnail with Play Button -->
<a href="https://youtu.be/xRzMlm2MxtM">
  <img src="https://img.youtube.com/vi/xRzMlm2MxtM/maxresdefault.jpg" 
       alt="Watch the LEPPF Showcase" 
       width="85%" 
       style="border-radius: 12px; 
              border: 2px solid #30363d; 
              box-shadow: 0 8px 24px rgba(0,0,0,0.5);">
</a>

<br><br>

🎵 &nbsp; **[▶️ Watch the LEPPF Showcase](https://youtu.be/xRzMlm2MxtM)** &nbsp; 🎵

<br>
<hr>
<br>

# 🎹 LEPPF — LEPP Piano Visual Game

**Piano skins, stackable visualizer plugins and screen transformations —
all reacting live to every note you play.**

</div>

# 🎹 LEPPF — LEPP Piano Visual Game

**Piano skins, stackable visualizer plugins and screen transformations —
all reacting live to every note you play.**

`Qt 6 / QML` · `QtWebEngine` · `GLSL` · `C++20` · `Windows x64`

> LEPPF is a **Game plugin of the LEPP Audio Engine**, not a standalone app.
> It ships as `leppf_game.dll` and runs inside a LEPP host such as **LEPP Control**.

<!-- Showcase video: drag leppf_showcase.mp4 into the GitHub editor here -->

</div>

---

Every section is collapsible — click a title to open it.

## Overview

<details open>
<summary><b>What LEPPF is</b></summary>

<br>

Every note — from your keyboard, a MIDI controller, a MIDI file or a mouse click — is sent to:

| Component | What it is | Folder |
|---|---|---|
| **Piano skin** | the keyboard itself (2D QML or a 3D scene) | `src/qml/SKINS/` |
| **Plugin** | a visual area above the piano; several can be stacked | `src/qml/PLUGINS/` |
| **Transformation** | a shader that warps whatever is on screen | `src/qml/TRANSFORMATIONS/` |

Drop a file in its folder and it appears in the menus.
Whatever you can do in web visuals, you can do here — plus `.frag` shaders.

</details>

## Connect it to LEPP Control and play

<details open>
<summary><b>Step by step (video)</b></summary>

<br>

<!-- 🎬 VIDEO: connecting LEPPF to LEPP Control — drag the .mp4 into the GitHub editor here -->

1. Build LEPPF → `build\Release\leppf_game.dll`.
2. Start **LEPP Control**.
3. **GAME** row → **Browse DLL…** → pick `leppf_game.dll` → name it once → **Add and select**.
4. **GRAPHICSINFO → On**, implementation **Note events (SoundFont / LEPPEW)** — this is how notes
   played in LEPP Control reach LEPPF's visuals.
5. Choose an **INPUT MODE** (`NativeKeyboardHook` / `MIDI`) and an **IMUSICENGINE**, then play.

</details>

## The note event — where your animation happens

<details open>
<summary><b><code>onNoteEvent(note, isPressed)</code></b></summary>

<br>

Every skin and plugin has one function the host calls for **every note on and every note off**:

```qml
function onNoteEvent(note, isPressed) {
    // note:      "C4", "F#5", ...
    // isPressed: true on key down, false on key up
}
```

**This is the function you override.** It is deliberately the only hook: *you* decide how your
visual reacts to a note — spawn particles, pulse a light, start a timer, ignore releases, count
chords. The host only tells you *which note* and *when*.

</details>

## Interfaces — how to create each component

<details>
<summary><b>Plugin (<code>Plugin2DInterface</code>)</b></summary>

<br>

Create `src/qml/PLUGINS/MyPlugin.qml`:

```qml
import QtQuick 6.5
import "../plugin_interfaces"

Plugin2DInterface {
    id: plugin
    pluginName: "My Plugin"          // ← set: name in the menu
    bgColor: "transparent"           // ← optional: transparent stacks cleanly

    function onNoteEvent(note, isPressed) {      // ← override: your reaction
        if (!isPressed) return
        let p = plugin.mapFromItem(note, undefined, 0)   // x position of that key
        dot.x = p.x - dot.width / 2
        pulse.restart()
    }

    Rectangle { id: dot; width: 60; height: 60; radius: 30; color: "#00ffff"; opacity: 0; y: plugin.height - 80 }
    NumberAnimation { id: pulse; target: dot; property: "opacity"; from: 1; to: 0; duration: 400 }
}
```

| You set / override | Required |
|---|---|
| `pluginName` | yes |
| `onNoteEvent(note, isPressed)` | yes |
| `bgColor`, `isTraining` | optional |

Helper you can call: `mapFromItem(note, px, py)` → the key's screen position.
Web content (three.js, canvas…) works too: put a `WebEngineView` inside and forward notes with
`view.runJavaScript(...)` from `onNoteEvent`.

</details>

<details>
<summary><b>Piano skin (<code>PianoSkinInterface</code>)</b></summary>

<br>

Create `src/qml/SKINS/MySkin.qml` (start from `DefaultPianoSkin.qml`):

```qml
import QtQuick 6.5
import "../plugin_interfaces"

PianoSkinInterface {
    id: skinRoot
    pluginName: "My Skin"            // ← set: name in the menu

    Row {
        anchors.fill: parent
        Repeater {
            model: root.whiteKeys    // note names, provided by the host
            delegate: Rectangle {
                id: key
                property bool pressed: false          // ← the default onNoteEvent toggles this
                property string note: modelData
                width: parent.width / root.whiteKeys.length; height: parent.height
                color: pressed ? "#00ffff" : "white"; border.color: "black"
                Component.onCompleted: skinRoot.keys[note] = key   // ← register every key
                MouseArea {
                    anchors.fill: parent
                    onPressed:  { root.broadcastNote(key.note, true);  backend.note_on(key.note)  }
                    onReleased: { root.broadcastNote(key.note, false); backend.note_off(key.note) }
                }
            }
        }
    }
}
```

| You set / override | Required |
|---|---|
| `pluginName` | yes |
| register keys: `skinRoot.keys[note] = keyItem` (item has `pressed`) | yes |
| on click: `root.broadcastNote(...)` + `backend.note_on/off(...)` | yes |
| `onNoteEvent(note, isPressed)` | optional — default sets `keys[note].pressed` |
| `category` | optional — menu group |

</details>

<details>
<summary><b>Transformation (<code>.frag</code> + <code>shaders.json</code>)</b></summary>

<br>

1. Write `src/qml/TRANSFORMATIONS/MyWarp.frag` — it reads the screen as `source`:
   ```glsl
   #version 440
   layout(location = 0) in vec2 qt_TexCoord0;
   layout(location = 0) out vec4 fragColor;
   layout(std140, binding = 0) uniform buf {
       mat4 qt_Matrix;
       float qt_Opacity;
       float n;                                   // ← your parameters
   };
   layout(binding = 1) uniform sampler2D source;  // ← the screen being transformed

   void main() {
       vec2 uv = qt_TexCoord0;
       uv.x += sin(uv.y * 20.0) * n;
       fragColor = texture(source, uv) * qt_Opacity;
   }
   ```
2. Compile: `"%QT_ROOT%\bin\qsb.exe" --glsl "100 es,120,150" --hlsl 50 --msl 12 -o MyWarp.qsb MyWarp.frag`
3. Register it in `shaders.json`:
   ```json
   { "name": "My Warp", "file": "MyWarp.qsb",
     "parameters": [ { "name": "n", "type": "real", "default": 0.02 } ] }
   ```

| You provide | Required |
|---|---|
| `source` sampler + `qt_TexCoord0` / `fragColor` | yes |
| one uniform per parameter, same names as in `shaders.json` | yes |

</details>

## Dynamic shaders — how transformations are applied at runtime

<details>
<summary><b>How it works</b></summary>

<br>

A `.qsb` is only the GPU program; QML needs a `ShaderEffect` around it that holds the parameter
values. LEPPF **writes that wrapper at runtime** whenever you pick a shader or change a parameter:

```
pick shader / edit parameter
   │
   ▼  backend.getShaderCode("fisheye.qsb", { n: 0.2 })        C++ writes QML as text:
   │      ShaderEffect { fragmentShader: ".../fisheye.qsb";  property real n: 0.2 }
   │
   ▼  backend.writeTempShader(code)                          → temporary .qml next to Main.qml
   ▼  Qt.createComponent(tempFile)                           → a live QML component
   ▼  area.layer.effect = component                          → the area is drawn through the shader
```

- A **number** parameter becomes `property real name: value`.
- An **object** parameter (`{ "from": 0, "to": 6.283, "duration": 10000, "loops": "Animation.Infinite" }`)
  becomes `property real name: from` **plus** `NumberAnimation on name { ... }` — that is how
  animated transformations keep moving.
- The previous temp file is deleted on every change.

So a new transformation needs no C++ and no QML: just the `.frag`, the `.qsb` and its JSON entry.

</details>

<details>
<summary><b>What this technique is — and how it compares</b></summary>

<br>

**In one line:** a *manifest-driven runtime effect loader* — effects are described as **data**
(shader + parameters + animations), and the QML that would normally be hand-written is
**generated and loaded at runtime**.

**Building blocks (all standard Qt):**

| Piece | Qt feature |
|---|---|
| compiled shader | `.qsb` from the `qsb` tool |
| shader as a QML item | `ShaderEffect` |
| apply it to *any* item | `layer.enabled` + `layer.effect` |
| create QML at runtime | `Qt.createComponent` (LEPPF) / `Qt.createQmlObject` |

**Related tools:** Qt Quick Effect Maker and `QtQuick.Effects` (effects authored at design time), and
engines like Godot/Unity that expose shader uniforms as editable fields.

**What LEPPF adds on top:**

- **Zero-code effect plugins** — a `.qsb` + a JSON entry; no QML, no C++, no rebuild.
- **Animation as data** — `{ "from", "to", "duration", "loops" }` becomes a `NumberAnimation`
  (most parameter systems only handle static values).
- **Works on anything** — QML, particles, or a whole WebEngine/three.js page, warped as one texture.
- **Stackable at runtime** — pick and edit per screen area while the music plays.

**Known weaknesses (and the fix):**

| Today | Better |
|---|---|
| writes a temp `.qml` file to disk | build it in memory with `Qt.createQmlObject(code, parent)` |
| rebuilds the effect on every parameter edit (small hitch) | create once, then set `effect.<param> = value` |
| parameters listed by hand in `shaders.json` | read uniform names/types from the `.qsb` itself (`QShader` reflection); keep JSON for defaults, ranges, animations |

**Could it be a reusable library?** Yes — as a small QML module, e.g.
`DynamicShaderEffect { manifest: "shaders.json"; shader: "Fisheye"; source: anyItem }`,
with in-memory creation and `.qsb` reflection. That would let any Qt Quick app load shader effects
at runtime without writing code.

</details>

## Building

<details>
<summary><b>Requirements & CMake</b></summary>

<br>

| | |
|---|---|
| OS | **Windows 10/11 x64** (Windows-only today) |
| Compiler | Visual Studio 2022 (MSVC v143) |
| CMake | ≥ 3.21 |
| Qt | 6.10.1 `msvc2022_64` — Core, Gui, Qml, Quick, Widgets, QuickControls2 |
| WebEngine | Qt 6.10.1 WebEngine runtime (from a PySide6 6.10.1 install) |
| LEPP | a built engine tree (`lepp-sdk/Release/leppConfig.cmake`) |

| CMake variable | Default |
|---|---|
| `LEPP_BUILD_DIR` | `..\build_new` |
| `QT_ROOT` | `C:/Qt/6.10.1/msvc2022_64` |
| `PYSIDE6_ROOT` | path to a PySide6 6.10.1 install |

```bat
cd LEPPF_GAME
build_game.bat
```

Output: `build\Release\leppf_game.dll` with `qml\` and the Qt runtime beside it.

</details>

## To do & improvements

<details>
<summary><b>Timing & latency — react at note time</b></summary>

<br>

- **Push notes instead of polling.** Host notes reach LEPPF by polling the GraphicsInfo cache once per
  host frame (up to a frame of delay). A direct note callback would make visuals react at note time.
- **Batch web calls.** Each note to a web plugin is one async `runJavaScript` round-trip to another
  process. Batch all notes of a frame into one call, or use a `QWebChannel`.
- **Frame-synced plugin timers.** Several plugins drive their maths from 16 / 32 ms QML `Timer`s that drift
  against the render loop. Use `FrameAnimation` (one update per rendered frame, real `dt`).
- **Don't rebuild shaders on every parameter change.** Each edit writes a temp file and creates a new
  component (a visible hitch). Build the component once and set its properties directly.
- **Own render loop.** The Qt event loop is pumped by the host's `tick()`; a slow host frame stalls LEPPF.
  Give LEPPF its own thread or a fixed-rate loop.
- **MIDI playback timing.** The MIDI player advances on host frames; schedule events from a
  high-resolution clock (or the audio clock) to remove jitter.
- **Keep `onNoteEvent` light.** It runs on the GUI thread for every plugin and every note; heavy work
  there delays all other plugins. Queue the work and do it in the next frame.
- **Fewer GPU contexts.** Every web plugin is its own WebGL context and offscreen layer; stacking many
  heavy ones costs GPU memory and frame time. Share views and disable `layer` when no shader is set.

</details>

<details>
<summary><b>Lighter & faster — performance</b></summary>

<br>

**GPU**
- **Render scale per plugin.** Let heavy shaders (raymarchers, fractals) render at ½ or ⅓ resolution
  and upscale — the biggest single win on integrated GPUs.
- **Pause what you can't see.** Stop the render loop of hidden or fully covered plugins and areas.
- **One WebGL context for all web plugins.** Several views each with their own context and process
  multiply GPU memory; a shared view with sub-scenes is far lighter.
- **Disable `layer` when no transformation is active** — every enabled layer is an extra offscreen
  texture and an extra pass per frame.
- **Cap the frame rate** of decorative plugins (30 fps is plenty for backgrounds).

**CPU / memory**
- **No per-frame allocations** in hot paths (arrays, strings, objects created every frame → GC stalls).
  Example: the QML timers build `runJavaScript("…" + value.toFixed(4) + …)` strings 30–60× per second.
- **Particle pools.** Reuse particle objects instead of creating and destroying them per note.
- **Bundle libraries locally** (three.js etc.): no network at startup, faster and offline-proof loads.
- **Lazy-load plugins.** Load a plugin's page only when it is selected, and unload it when removed.
- **Trim `src/qml/`** of test files and backups so startup scans fewer files.

**Measure first**
- Add a per-plugin frame-time readout (the *Observe Load* popup is a stub today) so every change
  above is backed by numbers: ms per frame, GPU memory, dropped frames.

</details>

<details>
<summary><b>Dynamic shaders → a reusable Qt Quick library</b></summary>

<br>

Steps to turn the runtime shader loader into a standalone contribution:

1. **In memory, no temp files.** Replace `writeTempShader` + `Qt.createComponent(file)` with
   `Qt.createQmlObject(code, parent)` — no disk I/O, nothing to clean up.
2. **Create once, update live.** Build the effect once per shader, then assign parameters directly
   (`effect.n = 0.3`) instead of regenerating the QML on every edit — removes the hitch.
3. **Read parameters from the shader itself.** A `.qsb` contains reflection data (uniform names and types);
   read it with `QShader` so `shaders.json` only adds what the shader can't know: defaults, ranges, labels,
   animations.
4. **A clean component API**, e.g.
   ```qml
   DynamicShaderEffect {
       manifest: "shaders.json"
       shader: "Fisheye"
       source: anyItem            // any QML item, plugin, or web view
       params: ({ n: 0.2 })
   }
   ```
5. **Validation & errors.** Reject unknown parameters and type mismatches with clear messages instead of
   a broken component.
6. **Optional runtime compile.** Accept `.frag` directly and bake it with Qt's shader tools at load time,
   so authors never run `qsb` by hand.
7. **Package it.** A standalone QML module with examples, tests and docs, independent of LEPP —
   publishable on GitHub / the Qt marketplace.

</details>

---

<div align="center">
<sub>Sound by LEPP · visuals by LEPPF</sub>
</div>
