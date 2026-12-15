# Mouth Pedal — a physical mouth as a guitar pedal

> **Early stage.** The Mouth Pedal is a starting point, not a finished product. Nothing is
> finished yet, and there is a long road ahead (see [The road ahead](#the-road-ahead)). Treat everything
> here as a snapshot of work in progress.

**Another pedal for your board, built differently.** The Mouth Pedal is a sound effect for
[LEPP](../README.md). Where a wah, a filter or a tremolo pedal uses a fixed circuit, this one runs
your guitar through a simulated throat and mouth (larynx, tongue, lips, teeth) and lets you play
that mouth: open and close it on every note, flick the tongue, round the lips, whistle, tremble.
It is physics, not a sampler: nothing is played back, and when you stop playing it is silent.

https://github.com/user-attachments/assets/f53cb55b-a909-463e-b402-2dbc3ad3a76e



*Click for the 36-second demo with sound: LEPP Studio loads a free VST3 guitar (Ample Guitar M
Lite) playing Eruption (Van Halen, MIDI), with the Mouth Pedal as its effect.*

| Wah on every note | La-la-la | Counting |
|---|---|---|
| [![wah](docs/media/mouth_pedal_eruption_1_wah.jpg)](docs/media/mouth_pedal_eruption_1_wah.mp4) | [![la-la-la](docs/media/mouth_pedal_eruption_2_lalala.jpg)](docs/media/mouth_pedal_eruption_2_lalala.mp4) | [![one two three four five](docs/media/mouth_pedal_counting.jpg)](docs/media/mouth_pedal_counting.mp4) |

## The idea

Many classic guitar pedals imitate a mouth without knowing it: a wah is a vowel sweep, a talk box
is a real mouth, a filter or a tremolo is a mouth opening and closing. The Mouth Pedal starts from
the mouth itself. The goal is to use it to mimic the whole family of guitar pedals, while giving
more control than any of them: every part of the mouth is a parameter you can move, script and
set the range of, instead of one knob on a fixed circuit.

And because it is a model of a body, not a recording, the body can change too: a longer or
shorter throat, another mouth, other teeth or none.

## What it does today

- **Effects on every note.** A wah, a "la", or any effect you pick, fired on each new note, on tempo.
- **A library of mouth effects.** Waaah, tongue left-right and circles, snake, flutter, in-out, a rolled R, whistle, tremolo, vibrato.
- **Programmable.** Every effect is a short plain-text script: mouth poses, keyframes and LFOs on every articulator, edited in the pedal's Events tab.
- **Works as a pedal.** Footswitch or key (F9) to fire, timed or per-note triggering, in LEPP's effect chain on any engine or a real guitar.
- **Several mouths.** Ready mouth files in `assets/voices/`, each a different body and larynx.
- **Extra: speaking.** It can also say simple lines (stored mouth shapes; your guitar gives pitch and rhythm).

## Where it stands

| Part | State | Measured |
|---|---|---|
| Effects on every note (wah, la) | **Weak** | Fires on each new note, on tempo, with no stutter in fast solos. |
| Tongue left-right and circles | **Weak** | 10–15 dB swings with a real tongue contact. |
| Waaah, rolled R | **Weak** | Clear vowel sweeps (F1 450→820 Hz). |
| Tremolo, echo, tongue up-down, flutter | **Weak** | 2–5 dB: audible, but faint. |
| Whistle | **Weak** | The pitch follows the mouth shape, but stays low (440–1080 Hz). |
| Vowels (the mouth's accuracy) | **Weak** | 94–96% formant accuracy across the four ready mouths. |
| Natural sound | **Weak** | An independent age/gender model ([audEERING](https://zenodo.org/records/7761387)) hears a natural human voice, not a synthetic one ([scorecard](docs/media/scorecard.txt)). |
| Throat off (talk box mode) | **Weak** | Effects work; clarity is lower than with the throat on. |
| 3D mouth | **Weak** | Lips, teeth and tongue at about 95 fps on an Intel laptop GPU. |
| Speaking (extra) | **Weak** | A speech recogniser ([Vosk](https://alphacephei.com/vosk/)) gets 94–99% of the words on test sentences; words come from stored mouth shapes. |

Breath and consonant air are noise-like, but they are made from your note: no note, no air.

## The road ahead

- **A 3D tube and mouth.** Today the sound comes from a 2D model of the mouth (a side view turned into a tube). The idea is to make the tube and mouth fully 3D.
- **Mimic the classic pedals.** Wah, filter, tremolo, talk box and more, as mouth presets, each with more control and range than the original.
- **Stronger effects:** tremolo, echo, tongue up-down and flutter are still faint; the whistle stays low.
- **An effect editor** with presets, so new effects need no script writing.
- **Every part a setting:** teeth (or none), lips, tongue, throat, larynx, with presets, sound and 3D together (see [ROADMAP.md](ROADMAP.md)).
- **Talk box (throat off) mode** needs the same care the throat-on mode got.
- **Live use** with a real guitar and a footswitch, in a band.
- **Speaking (extra):** words from the mouth itself, and fitting a mouth to a recorded voice.

## Listen (video in the end in case the audio messages don't work)

**Mouth effects**

| Listen | What you hear |
|---|---|
| [tongue effects](docs/media/vm09_tongue_effects.mp3) | Left-right, slow and fast, up-down, circles, snake, flutter, in-out, wah. |
| [waaah and mouth effects](docs/media/vm10_waaah_and_mouth_effects.mp3) | Waaah, tongue tricks, vibrato, tremolo, echo. |
| [whistle positions](docs/media/vm11_whistle_positions.mp3) | Five mouth shapes, soft then hard blowing. |

**Extra: speaking**

| Listen | What you hear |
|---|---|
| [counting](docs/media/vm14_counting.mp3) | "One two three four five" on the guitar's notes. |
| [target vs mouth](docs/media/vm01_old_vs_new_vs_source.mp3) | A line three times: an older version, the current mouth on guitar, then the voice it copied. |
| [real recordings, then the mouth](docs/media/vm03_real_people_then_the_mouth.mp3) | Four real speakers (LibriSpeech, CC BY 4.0), each followed by the mouth copying them. |
| [six source voices](docs/media/vm04_six_target_voices.mp3) | One line from six source voices, same mouth and guitar. |
| [another target](docs/media/vm05_male_target_then_guitar.mp3) | A different voice, then the mouth copying it (an earlier version). |



https://github.com/user-attachments/assets/60463b11-30f5-4005-b275-9358a3a0325a




## How to use it (LEPP Studio, as in the video)

1. Open **LEPP Studio** and stay on the **Rack** page.
2. **Engine**: pick your instrument. For a VST3, add it once under *Library → + VST3 instrument*, then choose
   it in the engine list. A VST3 engine gets two buttons: **play midi** (give it a .mid file) and **rec**
   (record what you hear to a WAV). With a real guitar, set **Input** to your sound card instead.
3. **+ fx → the Mouth Pedal**, then click its round button to open it.
4. In the pedal's window (Perform tab), choose a **mouth**, then:
   - **An effect on every note:** pick `wah_note` or `la_note`, turn **skit mode off**, and turn on
     **fire the selected event on every new note**.
   - **Other effects:** pick `waaah`, `lolo_side`, `tongue_circle`, … and press **START** or the pedal key (F9).
   - **Your own effect:** edit or add one in the Events tab (poses, keyframes, LFOs).
   - **Extra, say a line:** pick a line (`hello`, `count`, …) and press START.
5. Play, or press **play midi**.

## How it works

| Layer | What | Source |
|---|---|---|
| Tube | Kelly–Lochbaum waveguide, 40 sections at 2×fs, nasal branch via a 3-port junction, volume-velocity radiation | Kelly & Lochbaum 1962; Smith, *Physical Audio Signal Processing* |
| Mouth | 2-D midsagittal geometry: jaw rotating on the condyle, tongue riding ~70% on the jaw, tip, lips, incisors, palate → distance d per grid line → area A = α·d^β | Mermelstein 1973; Maeda 1990; Heinz & Stevens 1965 |
| Larynx | Your note moves the vocal folds; the airflow through them is solved against the tube | Titze 2008 |
| Gestures | Each target pose is reached by critically-damped articulator dynamics; uncontrolled articulators coarticulate toward the next one | Browman & Goldstein 1992; Saltzman & Munhall 1989 |
| Sources | Turbulence at the constriction, release bursts, aspiration, all scaled by your playing | Stevens 1998 |

**Throat off** — the guitar enters at the back of the mouth (a talk box).
**Throat on** — the full tract from the larynx: pharynx, mouth, nose.

## Build

Build LEPP first, then from this folder:

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -T "version=14.44" -DCMAKE_TOOLCHAIN_FILE=../vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
```

From Git Bash, `./dev.sh <target>` does the same. The pedal's DLL and its effects folder land in
`build/Release`. Load it in LEPP via *Library → + component DLL*.

## Using the pedal

- **Pedal key**: F9 by default (any key; set it in Settings, so any USB footswitch or page-turner works), or the on-screen START button.
  Pressing during silence **arms** the effect: it waits for your note. Pressing while you play starts it at once.
  "Timed pedal" presses for you every N seconds; "fire on every new note" presses on each note.
- **Effects** are edited in the Events tab: `pose …` sets the mouth, `key <ms> …` adds keyframes, `lfo tip_lat sine 6 1` moves an articulator over time.
- **Voice tab**: tract length, mouth and lip width, palate, teeth.
- **Free play tab**: drive every articulator live, then copy the shape as a `pose` line.
- **Guitar <-> voice** knob: 0 keeps the guitar's own tone and only moves the resonances; 1 adds the human lip radiation.
- Distorted leads work best: more harmonics give the mouth more to shape.

## Known limits

- /i/ F2 tops out at ~2400 Hz with the throat on (published mean 2761). It is still heard as /i/.
- Plosive bursts are triggered, not simulated from air pressure.
- ER's F3 is too high (2.36 kHz vs 1.93). There is no sublingual cavity model.
- The 3D mouth (`plugin/Mouth3D.cpp`) is drawn with OpenGL 3.0 inside the pedal window and shown through ImGui. Raylib was not used, because it would have started a second GLFW context inside LEPP's process. LEPP has since bypassed that problem, so the mouth is meant to move safely to raylib; that move is not done yet.

## The 3D mouth asset

`assets/mouth.hsm` is built by `tools/assets/build_mouth.py` from:
- **Google GNM Head v3** (Apache-2.0, `huggingface.co/google/gnm-v3`): lips, the skin around them, the inner mouth wall, and its measured lower-face and tongue deformation spaces.
- **CGTrader "Free Eyes and Inner Mouth"** (user-downloaded, not included): sculpted teeth, gums and tongue, aligned onto GNM's teeth.

Each control (jaw, round, spread, protrude, upper_raise, lower_drop, lower_raise, tip_out, tip_up, tip_lat, body_up, body_fwd) is projected onto the measured human deformation space, so lips and tongue only move as real ones do. The lower teeth and gums follow the jaw hinge exactly.

Rebuild:

```
tools/assets/split_obj.py EyesMouth_High.obj <dir>
tools/assets/build_mouth.py gnm_head.npz <dir> assets/mouth.hsm
```

## A note on the crackles in the demo

![LEPP's load meter during the recording](docs/media/mouth_pedal_dsp_load.png)

The demo crackles because it was recorded on an old laptop with many browser tabs open, while the
screen was being recorded at the same time. LEPP's load meter (above, lower left of LEPP Studio)
shows the DSP load at 40–114% of the time available, with hundreds of late audio blocks (SLOW).
On a normal machine the pedal runs at around **1–5% DSP**, and plays without crackles.
