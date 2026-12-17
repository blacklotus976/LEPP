# LEPP amp: what is wrong, block by block (2026-12-11)

How this was made: a graphify knowledge graph of `LEPPDLL/src/SoundEffects/GuitarAmp` (23 code files, 6 design docs:
3,794 nodes, 5,025 edges; `graphify-out/graph.html`), a read of the amp's whole signal path (`AmpEffect.cpp` `processOn`,
`preamp`, `coreBlock`, `voicedStages`, `powerAndStack`, `applyCabinet`), and four measurements through the shipped
`lepp_amp.dll` (no sound card involved). The papers are the ones the design docs say each block follows
(`LEPP_AMP_DSP_REFERENCES.md`).

## The short answer

You are right. The DSP blocks are mostly sound on their own, but the amp around them has four structural faults. Together they
produce exactly what you heard: controls that do nothing, gain that makes it weaker, and a sound that never settles into "an amp".

1. **One object does everything.** `AmpEffect` is a single class with 507 links in the graph and about 350 state variables
   in one cluster, with cohesion 0.01 (the loosest possible). It holds the preamp, power amp, cabinet, noise, gate, 59 pedals'
   slots, rate conversion, presets, SUPER locks, section levers, the screen and the CPU meter. Every new feature was added
   inside it, so every part can affect every other part.
2. **Too many parallel paths for the same job.** There are 3 preamps (classic tanh, classic triode, voiced), 2 power amps
   (classic, physical) and 3 cabinet modes (model, IR, both). On top of those sit the section levers, SUPER ranges and locks,
   and FREEZE. The preamp is also written twice, once per sample (`preamp`) and once per block (`coreBlock`), so the two
   copies can drift apart. No single path has been tuned to sound right end to end.
3. **49 of 119 amp controls do nothing in a fresh amp** (measured). Each depends on another switch that is off, and the screen
   gives no sign of it.
4. **The GAIN knob runs backwards** (measured). Turning gain up makes the amp 14 dB *quieter*, and gain 0 is total silence.

The amp's own delay is not a problem: **0.5 ms** through the whole amp and cabinet. Lag you felt comes from the screen, the
link between the screen and the audio, the sound card's buffer, or a pedal changing rate (which waits 1.2 s by design before
it swaps in).

## Measurements

### A. The GAIN knob (110 Hz sine at −20 dBFS, a normal note; default amp)

| GAIN | 0 | 1 | 2 | 3 | 5 | 7 | 10 |
|---|---|---|---|---|---|---|---|
| output (dBFS) | **silence** | −10.5 | −3.8 | −5.5 | −6.8 | −8.9 | **−17.4** |
| distortion (THD) | – | 1.5 % | 5.7 % | 19.7 % | 34 % | 57 % | 62 % |

Where the level is lost (output in dBFS, by which parts are switched on):

| parts on | gain 1 | gain 2 | gain 5 | gain 10 |
|---|---|---|---|---|
| preamp only | −15.3 | −7.0 | −9.0 | −8.5 |
| + tone stack | −22.2 | −14.0 | −12.8 | −15.7 |
| + physical power amp (the default) | −15.8 | −7.9 | −11.6 | **−21.2** |
| + classic power amp instead | −19.2 | −11.2 | −10.1 | −13.5 |

The preamp alone behaves (its level holds). At high gain the tone stack takes about 7 dB, and the **default physical power amp
takes another 5–6 dB**, so from gain 2 to gain 10 the amp drops 13 dB. Through the classic power amp the same change costs
2 dB. On a real amp more preamp gain means *louder and more compressed*, then flat once the power amp saturates (Pakarinen &
Yeh 2009). It never drops by 13 dB.

### B. Controls that do nothing (each changed at runtime from its default to its far end; spectrum and level compared)

Fresh amp: **49 of 119 dead.** On the START 3 preset: 12 dead. The dead ones, by cause:

| cause | controls |
|---|---|
| the NOISE section starts OFF | HUM, HISS, HISS COLOUR, BUZZ, FLOOR |
| the voiced preamp is off (it is a preset-only key: no switch on the screen turns it on) | GAIN POS, IN GAIN, STAGE GAIN, INVERT, GAIN SPLIT, CLEAN HEADROOM, POST GAIN, STACK POS, LAST BIAS, MILLER, CATH Hz/dB, BLEED Hz/dB, POT BRIGHT, POT LP |
| MIC 2 is off | MIC2 LEVEL/DIST/ANGLE/DELAY/PAN/FLIP, ALIGN |
| no IR loaded | IR BLEND, IR MIX |
| CABLE is off | PICKUP H, LOAD k |
| the gate is off | GATE REL, GATE HOLD |
| the physical power amp is on | PRES POST, RES POST (classic-amp-only knobs) |
| other | ROOM SIZE (room 0), WIDTH (mono in), MIC1 PAN |
| section levers | all 9 levers change nothing in a fresh amp, because their "plain" values equal the defaults |

The screen also silently discards a turn in three more cases: a knob under a lever that is OFF (stored for later), a SUPER
preset's locked keys, and FREEZE. In each case the knob moves and nothing is heard.

### C. Delay through the amp: 0.12 ms to the first sound, 0.5 ms to the peak (cabinet on).

### D. Bugs found on the way
- TUBES selector: 5 names (6L6, EL34, KT88, 6V6, EL84) but range 0..3. **EL84 can never be picked.**
- `processTimed` returns on its first line; the AMP ON crossfade below it is dead code (AMP ON works through the slot fade instead).
- The input gate's comment says "soft-knee expander, −60 dB floor"; the code is a hard gate down to −120 dB.

## Block by block: the paper versus what we do

| block | what the paper does | what LEPP does | verdict |
|---|---|---|---|
| **Preamp stage** (Pakarinen & Yeh 2009; Koren triode; Dempwolf/Macak) | A triode stage is a nonlinearity **with memory**: the cathode bypass cap and the coupling cap move the operating point under a hard note (bias shift, "blocking"), the plate load sets the gain (about 35–60× a stage), and grid current clips the input. Gain is physical; each stage's output level follows its input. | A static curve per stage (tanh, or the Koren table with ADAA), followed by a coupling high-pass. Each stage's output is **divided by the curve's value at the current drive** (`t / norm`), so every stage is levelled to about 1 whatever the drive. Gain becomes "shape only"; the real gain structure is gone. Bias shift (BLOOM) exists but is a separate add-on. | Wrong at the foundation. Levelling every stage is why the amp never "opens up", and why the level feeding the power amp has nothing to do with real plate swings. |
| **ADAA / oversampling** (Parker et al. 2016; Bilbao et al. 2017) | ADAA on each static curve, with oversampling as needed. | Implemented correctly (1st and 2nd order, min-phase half-band). | Good. |
| **Tone stack** (Yeh & Smith 2006, FMV) | One passive network: bass, mid and treble interact, with an insertion loss of 10–20 dB the next stage makes up. | The FMV stack **plus 5 extra RBJ bands in series** (bass, mid, scoop, treble, cut). The stack's loss is not made up by a following stage. | Two tone controls stacked. At high gain the stack takes 7 dB because nothing makes it up as the next tube would. |
| **Power amp** (Pakarinen & Yeh 2009; Cohen & Hélie 2010 push-pull) | Phase inverter → push-pull pair → output transformer, with global NFB from the speaker winding; the speaker's impedance in the loop gives presence/resonance. Saturates into a **flat ceiling**: more drive = same loudness, more compression. | Two models. *Classic* (`powerClip` + sag + EQ presence) is a static clip and loses about 2 dB with gain, close to physical behaviour. *Physical* (the default) loses 13 dB from gain 2 to 10. | The default model has a level fault: a saturating power amp must not lose 13 dB as drive rises. Most likely its sag or bias excursion is far too strong. |
| **Sag** (Pakarinen & Yeh 2009) | The B+ falls with average current over tens of ms; the ceiling drops a few dB. | Classic: an envelope, at most about −2 dB (sensible). Physical: its own supply model (see above). | Classic is fine; the physical model needs checking. |
| **Cabinet** (Zölzer DAFX; LEPP docs call it "the biggest realism gap") | Products use measured IRs (Neural DSP, Fractal, Helix, Kemper). Parametric speaker models are a fallback. | Default = the **parametric model** (speaker HP, breakup peaks, comb taps, baffle, mic directivity), fitted to Celestion curves. IR mode exists, but no IR ships. | This is the largest single gap in "does it sound real". A parametric cabinet cannot match an IR's dense, irregular response. |
| **Gate** (Reiss & McPherson 2014) | An expander with hysteresis, attack, hold and release. | A hard gate with hysteresis and hold. Fine, but only before the amp. | Fine. |
| **Presets / SUPER / levers** (no paper: our own layer) | — | A knob can be locked, clamped, stashed or frozen, silently. | The main cause of "I turned it and nothing happened", together with B above. |

## What to do: a fix plan, in order

1. **Fix the level structure (biggest audible gain, small change).** Remove the per-stage levelling (`/ norm`) and give each
   stage a real fixed gain (the triode's µ·Rp/(Rp+rp), about 35×). The coupling network and the next stage's curve then do the
   compressing, as on a real amp. Add the tone stack's make-up gain as the next stage would. Make the power amp saturate to a
   **ceiling**, not lose level; find and fix the physical model's 13 dB loss. Acceptance test: from GAIN 2 to 10 the output
   rises, then stays within ±2 dB.
2. **One preamp, one power amp, one cabinet path by default.** Choose the triode-curve preamp with its voicing as *the* preamp,
   and remove the classic tanh path from the screen (presets that use it map onto the triode with a soft-clip setting). Keep one
   power amp (whichever passes test 1). Delete the per-sample preamp copy and keep the block version only.
3. **No dead controls.** Each control is either live or visibly disabled (greyed, with a note such as "needs MIC 2 ON").
   Run `deadknobs.py` in the test suite so a dead control fails the build. Remove the 15 voiced-preamp knobs from the screen
   until their switch exists.
4. **Split `AmpEffect`.** Make `Preamp`, `PowerAmp`, `Cabinet`, `Board` (pedals and rate runs), `PresetState` (SUPER, levers,
   freeze) and `UiBridge` separate classes with narrow interfaces. The audio path becomes Board → Preamp → Stack → PowerAmp →
   Cabinet → Board, readable in one screen.
5. **Ship a cabinet IR set we are allowed to ship** (our own measured speakers, or IRs under a licence that allows it).
   Captures stay for fitting only, as agreed. This is the biggest realism win after 1.
6. Small bugs: the TUBES range (add EL84), the dead AMP ON code, the gate comment.

Points 1 and 3 are what you will hear and feel straight away. Point 4 is what stops it getting tangled again.
