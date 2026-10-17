# HotStuff — a physical mouth for the guitar

A LEPP sound-effect DLL (`hotstuff.dll`, component **"HotStuff Mouth"**). Your guitar
becomes the throat's buzz, and a physically simulated mouth shapes it into words.
No AI, no neural nets, no recorded voices: just tube acoustics and geometry.

## How it works

| Layer | What | Source |
|---|---|---|
| Tube | Kelly–Lochbaum waveguide, 40 sections at 2×fs, nasal branch via a 3-port junction, volume-velocity radiation | Kelly & Lochbaum 1962; Smith, *Physical Audio Signal Processing* |
| Mouth | 2-D midsagittal geometry: jaw rotating on the condyle, tongue riding ~70% on the jaw, tip, lips, incisors, palate → distance d per grid line → area A = α·d^β | Mermelstein 1973; Maeda 1990; Heinz & Stevens 1965 |
| Gestures | Each phoneme is a target pose plus a constriction (place, degree), reached by critically-damped articulator dynamics; uncontrolled articulators coarticulate toward the next vowel | Browman & Goldstein 1992; Saltzman & Munhall 1989 |
| Sources | Guitar = voicing (gated off for F S T K P H). Turbulence noise at the constriction, release bursts, aspiration. All noise is scaled by your playing envelope | Stevens 1998 |
| Vowel table | Placed by a physics search (`tools/calibrate.cpp`) so the female body hits the Hillenbrand et al. 1995 female means. Mode A has its own table (talk-box physics) | — |

**Mode A** — the cable enters at the back of the mouth (upper pharynx, stiff driver end, like a talk box).
**Mode B** — the full tract from the glottis: larynx, pharynx, mouth, nose.

## Build

Lives in `AUDIO_ENGINE_CPP/HotStuff`. Build the engine first (`build_engine.bat`, producing `../build_new`), then from this folder:

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -T "version=14.44" -DCMAKE_TOOLCHAIN_FILE=../vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

From Git Bash, `./dev.sh <target>` does the same. Output: `build/Release/hotstuff.dll` plus `hotstuff_events/`.
Load it in LEPP Control via effect → Browse DLL…. Use `-DHOTSTUFF_BUILD_PLUGIN=OFF` to build only the core, tests and tools.

## Guitar or voice?

- **Mode B** has a *guitar <-> voice* knob (Settings; default 0.7). 0 keeps the guitar's own tone and only moves the formants. 1 adds the human lip-radiation tilt (brighter and more "spoken").
- **Mode A** is a talk box: the guitar enters at the back of the mouth and the lips always radiate, as a real mouth does. Its vowel shapes were calibrated separately, on what the guitar's harmonics actually sound like through that tube, anti-resonances included.
- **Speak amount** (default 0.7) keeps your dry guitar running in parallel, so the guitar feel stays and the mouth colours it. Chords work: the mouth is a linear filter.
- Distorted leads speak best: more harmonics give the mouth more to shape. Consonant hiss (F S T H) is kept soft, softer still in Mode A.

## Use

- **Pedal**: F9 by default (any key; set it in Settings, so any USB footswitch or page-turner works), or the on-screen PEDAL button.
  Pressing during silence **arms** the effect: it waits for your note, then speaks. Pressing while you're playing starts it immediately.
  The word only advances while you play. Stop, and it holds; stay silent and it ends, and the next press fires the next line (skit mode).
  "Timed pedal" presses for you every N seconds.
- **Events** (`hotstuff_events/band_intro.hot`, editable in the Events tab):
  `say fooooooti` → F:1 UW:6 T:1 IY:1 — a run of N letters = N time units.
  `phonemes V:1 AE:2 N:1` gives explicit control. Free play uses `pose …`, `key <ms> …` and `lfo tip_lat sine 6 1`.
- **Voice tab**: tract length (female 14.5 / male 17 / child 11.5 cm), mouth/lip width, palate, teeth.
- **Free play tab**: drive every articulator live, then copy the shape as a `pose` line.

## Check it

- `build/Release/hotstuff_tests.exe` — 39 self-checks covering tube theory, the 12 vowels, your two mouth experiments, an LPC listener, consonants, pedal logic, clock-follows-playing, scripts, stability, determinism and speed (~66× real time on one core).
- `hotstuff_render events/band_intro.hot all out.wav [--in my_di.wav --repluck] [--drive 6] [--mode A] [--char 0.7]` — hear it without LEPP. Renders made from real guitar notes are in `renders/`.
- `hotstuff_plugin_smoke hotstuff.dll` — loads the DLL exactly like LEPP does.

## Known limits (measured)

- /i/ F2 tops out at ~2400 Hz in Mode B (published female mean is 2761). It is still heard as /i/; Mode A reaches 2770.
- Plosive bursts are triggered at release, not simulated from pressure (the guitar supplies no airflow).
- ER's F3 is too high (2.36 kHz vs 1.93). There is no sublingual cavity model.
- The 3D mouth (`plugin/Mouth3D.cpp`) is rendered with OpenGL 3.0 inside the plugin window's own context and shown through ImGui. Raylib was not used: it would start a second GLFW context inside LEPP's process. If GL loading fails, the 2D view takes over. Lips only, on a dark studio background. GGX + clear-coat gloss, vertical creases on the base layer only, per-channel normals for subsurface glow, and a softbox reflection. An invisible depth-only face mask keeps the teeth inside the lips.

## The 3D mouth asset

`assets/mouth.hsm` is built by `tools/assets/build_mouth.py` from:
- **Google GNM Head v3** (Apache-2.0, `huggingface.co/google/gnm-v3`): lips, the skin around them, the inner mouth wall, and its measured lower-face and tongue deformation spaces.
- **CGTrader "Free Eyes and Inner Mouth"** (user-downloaded): sculpted teeth, gums and tongue, ICP-aligned onto GNM's teeth.

Each control (jaw, round, spread, protrude, upper_raise, lower_drop, lower_raise, tip_out, tip_up, tip_lat, body_up, body_fwd) is a rough intent projected onto the measured human deformation space, so lips and tongue only move as real ones do. The lower teeth and gums follow the jaw hinge exactly.

Rebuild:

```
tools/assets/split_obj.py EyesMouth_High.obj <dir>
tools/assets/build_mouth.py gnm_head.npz <dir> assets/mouth.hsm
```
