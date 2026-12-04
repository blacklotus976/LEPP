# LEPP Amp Suite: user manual (draft)

> Draft for review. Product name, prices and the final preset names are placeholders.

## 1. What it is

LEPP is a guitar rig in one plugin: a pedalboard of **56 pedals**, a **physical tube amp**, a **physical cabinet with a free
microphone**, and a **preset system** that saves the whole rig or any part of it.

Nothing in LEPP is a neural network or a sampled snapshot. Every block is a circuit model: the same input always gives the same
output, every knob behaves like the part it stands for, and the CPU cost is low.

## 2. The signal chain

`Guitar in → pedals (any order) → AMP (preamp → tone stack → power amp) → CABINET (speaker + box + mic + room) → DRUMS → out`

## 3. The amp

| Section | Controls |
|---|---|
| Preamp | GAIN, BRIGHT, STAGES (1–5), TIGHT, input GATE |
| Tone stack | BASS, MID, TREBLE, SCOOP, CUT, stack model, 5-band EQ |
| Power amp | MASTER, PRESENCE, RESONANCE, tube type, class A / AB, BIAS, SAG, WATTS, negative feedback |

The power amp drives the **speaker's real impedance curve**. With little feedback, the speaker's resonance swells the low end and
the top, the way a real amp does into a real cab.

## 4. The cabinet

Speaker, enclosure (1x12 to 8x10, closed or open back), and a microphone you can **place anywhere on the cone** (centre to edge),
at any **distance and angle**, with 4 mic types, a second mic to blend, and the room's early reflections.

## 5. Presets

* **PRESETS:** a whole rig, or one part of it (amp / cab / pedals / drum kit). FREEZE saves the part you are on.
* **Amp presets:** starting points *inspired by* well-known amps. Most are **fitted**: their knobs were set by measuring our amp
  against a recording of the real amp at one setting.
* **SUPER presets:** a whole amp, not one setting. The amp's build is locked and the panel shows *that amp's own knobs*. Each knob
  follows a curve measured across many recordings of the real amp at known settings, and each was checked on settings left out of
  the measuring. A SUPER preset is marked **FITTED** (checked) or **ESTIMATED** (too little data to check).
* **Cabinet SUPER speakers** ("… fit" in the speaker list): a speaker measured across many mic places on one real cabinet. Move the
  mic freely, and it stays close to that cabinet wherever you put it.

## 6. The pedals (56)

| Group | Pedals |
|---|---|
| Drive | BOOST, OVERDRIVE, DIST, FUZZ, CRUSHER |
| Dynamics | COMP, OPTO COMP, GATE, SWELL |
| Filter | WAH, ENV FILTER, LADDER, TALK BOX, ACOUSTIC |
| Pitch | OCTAVE, PITCH, HARMONY, DROP, UNDERTONE |
| Modulation | CHORUS, PHASE, VIBE, ROTARY, T-ZERO FLANGE, MOD, AUTO-PAN, HARM-TREM, RING MOD, FREQ SHIFT, DOPPLER |
| Delay & space | DELAY, BBD DELAY, TAPE ECHO, REVERSE, REVERB, ROOM, SHIMMER |
| Texture | GRAIN, GLITCH, SPECTRA, STRING, CORRUPT |
| Math | FOLD, HARMONIC, LORENZ, SINH-Z, Z-PLANE |
| Utility | TUNER, VOLUME, LOOPER, DRUMS |
| Seasonal | BELLS, SLEIGH, SNOWFALL, FROST, CROONER |

### DRUMS
A kit and a metronome after the amp. **[+]** adds a drum (15 kinds), each tuned to a note. Each drum has two knobs, **HITS** and
**PATTERN**, which together reach every possible rhythm of the bar, ordered from the most even to the most bunched. You can also
**click the steps on the screen** to turn them on and off; the knobs follow. The metronome's red steps are its accents.

## 7. CPU

LEPP picks the fastest code path your processor has (AVX2 or plain x64) when it starts, and runs on any 64-bit CPU. An
**ANTI-ALIAS** setting trades CPU for cleaner high gain.

## 8. Legal

All product names, trademarks and registered trademarks mentioned in LEPP and its presets belong to their owners. They are
used only to describe the amplifiers, cabinets and speakers that were studied when making the sounds. Their owners do not endorse
or sponsor LEPP and have no connection with it.
