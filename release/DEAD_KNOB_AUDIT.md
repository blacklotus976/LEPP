# Dead-knob audit: amp and cabinet (2026-12-02)

Tool: `tests/tools/dead_knobs.py` (all 116 amp and cabinet controls, each from its lowest to its highest value, in the setup where it
is meant to work, on a guitar-like take through amp and cabinet). Results: `data/dead_knobs.json`.

## Result: no dead controls left
- **111 of 116** change the sound measurably (level, tone or stereo) in a single min→max turn.
- **5 change the sound in a way a tone measurement can't see**, checked separately:

| Control | What it does | Proof |
|---|---|---|
| GATE REL | How fast the gate closes | The note's end moves from 0.84 s to 1.21 s (10 vs 500 ms) |
| GATE HOLD | How long the gate waits before closing | +30 ms on the same note |
| ANTI-ALIAS | Quality: HQ vs FAST oversampling | Aliasing −55 dB (HQ) vs −40 dB (FAST); the tone is the same on purpose |
| FX ORDER | The loop's effects before or after the cabinet | Changes nonlinear loop effects (bitcrusher, drive) completely. Echo, reverb and panning sound the same either way, as in reality: a speaker and an echo are both linear, so their order doesn't change the sound |
| POWER MODE (A) | Class A | Was a **real bug**, fixed (below) |

Note on GATE: its threshold runs from −78 to −20 dBFS, so on a normal guitar it starts closing from about 0.6–0.8. That's correct
for a noise gate, but most of the knob's lower half acts only on very quiet noise.

## Bugs found and fixed
1. **POWER MODE "A Cathode" (class A) never reached the power amp.** The class A flag was set after the power amp was built, so
   class A always ran as class AB. Fixed in AmpEffect.cpp (set before the build).
2. **Class A, once working, was 13 dB quieter** than AB when driven. Its current ceiling was 60% of AB's; it's now 85%, with a level
   make-up. Measured: within 2 dB of AB at normal levels, about 7 dB under when cranked, with more 3rd harmonic and earlier
   compression (the class A character), and a stronger 2nd harmonic at low levels.
   - Affects one preset: "Vox AC15 (class A)", which until now secretly ran as class AB. No SUPER uses class A.
3. **The fitter's renderer left up to 255 raw input samples at the end of every render** (a small, constant error in every score).
   Fixed in fit_amp.py. The test tools had the same bug and are fixed too.

## Subtle, not dead
- POWER MODE "AB Cathode" vs "AB Fixed": about 0.5 dB difference in the 2nd harmonic on a steady hard note. Cathode bias acts on the
  dynamics (it squashes and recovers after hard hits), so it's heard more in playing than on a sine. The AC30 SUPER is fitted
  with it; making it stronger would need an AC30 refit.
