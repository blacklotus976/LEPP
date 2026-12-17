# Morning report, 2026-12-16 (overnight work while you were away)

Nothing is committed or pushed. Every change sits behind a new key whose old value keeps saved presets as they were, or behind a new TYPE past the old ones.
Every build tonight passed the checks: presets bit-identical, no clicks, pedal DLL identical, UI, determinism, and old pedal types bit-identical to the old DLL.
Details and the full night log: `OVERNIGHT_PLAN.md` (NIGHT 2026-12-16) and `PEDAL_TARGETS.md` (sections 6 and 7).

## 1. Amps: the all-knobs search against real amps

Scores are dB of band error on the test take, which was never fitted (lower is better). "Panel" is the earlier fit that used only the front-panel knobs.
"Floor" is what a perfect fixed EQ on top of ours would reach: the part of the miss that is not EQ.

| Amp | Panel | Full search | Floor | Notes |
|---|---|---|---|---|
| Mesa Mark V Extreme | 1.97 | **1.38** | 1.28 | best match; EQ error within ±0.8 dB |
| Mesa Mark V Clean | 1.45 | 1.40 (rerun 1.32) | 1.17 | the rerun scored better on the band loss but MR-STFT went 1.70 → 4.46: it took the ACOUSTIC amp model, which cuts 12 dB below 40 Hz and 6 dB above 16 kHz, where the band loss does not look. Kept the old fit (rerun in match_full2/rerun_n3) |
| Mesa 550 Burn | 2.19 | 1.42 (rerun 1.58) | 1.28 (rerun 1.48) | the rerun tied on train (1.58) but tested WORSE: it went to Shelves (24 live knobs), VOICE V2, none of the new keys. Keep the old fit (match_full2/before_rerun) |
| Ibanez TSA15 (Crunch) | 2.51 | 1.58 (TS in front: 1.66) | 1.47 | wants a ~10 dB mid hump no passive tone stack can make. Night5 tried our TS in front: worse (it set the TS near neutral and kept Shelves). Next idea: check its schematic for an active MID (then an active-mid stack type). Plain fit kept |
| Mesa 550 Crunch | 2.36 | 1.77 | 1.59 | |
| Mesa 550 Clean | 2.88 | 1.78 | 1.58 | |
| Engl (Drive) | 3.64 | 2.46 | 2.36 | soft notes too dark in ours |
| Blackstar HT-1 | 4.27 | 3.58 | 3.28 | its power stage is a triode (ECC82) push-pull: we have no triode power tube |
| Fender Blues Jr (V050) | – | 3.71 → **1.99** | 2.76 → 1.22 | the old miss was 60 Hz mains hum in the capture: now notched |
| Fender Blues Jr (V100) | – | 3.09 → **2.51** | 2.56 → 2.09 | left: ours darkens with level, the real one does not |
| Mesa Mark V Crunch | 2.52 | **2.06** | 1.86 | first full fit (its queue6 run failed). Took none of the three new keys; +2.4 dB at 89 Hz, −1.3 at 356–566 Hz. MR-STFT got worse (1.44 → 1.92): the band loss wins, the fine detail does not |
| Blackstar HT-5M | 2.78 | **2.48** | 2.40 | EQ is only 0.1 dB of the miss: the rest is clipping/dynamics. Took TREB TAPER 0.28, VOICE V1, the BASS amp model, TIGHT 0. Its power stage is a 12BH7 dual triode in push-pull (like the HT-1's ECC82): the same gap. Our TRIODE switch (a strapped pentode) was tried and not kept: a real small dual triode needs its own tube type |

**Matcher blind spot found at 10:00:** the band loss has no bands below ~45 Hz or above ~11 kHz, so a fit can drop the deep bass or the top octave for free. Out-of-band error of the full fits (ours − real, < 40 Hz / > 16 kHz): Mark V Crunch −8.0 / −4.5 dB (why its MR-STFT rose), 550 Clean −8.8 / +0.7, HT-1 −4.0 / −4.6, the rest within ±4. Fix after the queues (the rule forbids editing match_full while one runs): two guard bands (35 Hz, 18 kHz) or a small MR-STFT term in the loss.

**Clues and what was built from them** (each new key's old value = as before):
- **Treble pot taper:** the fitted treble sits where an audio-taper pot at noon would put it → **TREB TAPER** (`treb_taper`).
- **141 Hz on the 550s** (1.1–1.2 dB short; only the speaker-load frequency could reach it) → **LOAD Q** (`load_q`).
- **Three amps took the BASS amp model**: all it still changed was the later stages' low-cut floor → **STAGE LOW CUT** (`stage_hp`).
- **Hum:** the Blues Jr capture has a steady 60 Hz mains line, 24–27 dB over its neighbours (its gaps are edited-in digital silence, which hid it
  from a first quick check; I wrongly called it "not hum" for a few minutes). It was the whole "56 Hz miss": the fit chased it and pushed LOAD Fc to its
  floor. Now `tests/tools/hum.py` detects hum and the matchers notch both sides. No other ToneTwist amp or pedal hums.
- **FEEL OFF on three amps** was a matcher artefact: it started BLOOM at 0.1 where the amp's own is 0.8, the search stuck at 0.2–0.45, and FEEL OFF
  was the only way back to 0.8. Matcher start values fixed (applied before night5). But the TSA15 refit then took BLOOM down to 0.21 from 0.8: "the real amps want more bloom" is NOT confirmed; only the old start value was wrong.
- **Shelves beating the 10 real stacks:** on the TSA15 the fitted Shelves is a ~10 dB mid hump; every passive circuit misses it the same way
  (+5..7 dB at 70 Hz, −5..6 dB at 700 Hz): a passive stack only cuts. The TSA15 most likely has a Tube Screamer stage on that channel (not confirmed
  from a schematic). On the 550 Clean there is no shape reason (three circuits match Shelves within 0.3 dB at low level).
- Still open: 0.9–1.4 kHz is 0.6–1.7 dB short on HT-1, Mark V Extreme and the 550s; our peaks are a little less compressed than the real amps'.
- Tone-knob positions of the ToneTwist amps are not stated anywhere (I assumed noon). The JVM410H set has stated bass/mid/treble settings (needs your OK).

## 2. Pedals: first fits against real pedals, and what was built

| Real pedal | Before | Now | What was built |
|---|---|---|---|
| Ibanez TS9 (2 settings) | 1.03–1.14 (our DIST won) | **0.45 / 0.65** | **TONE STAGE + TONE** on the overdrive (the TS808 tone circuit, exact to 1e-12 dB); knobs land near the real ones |
| Klon (5 settings, Ge + Si builds) | 2.15–3.34 (our DIST) | **0.58 / 1.03 / 2.36 / 1.09 / 1.55** (night4, Klon type on all five) | **Klon** = overdrive TYPE 5, the whole circuit; TONE with an audio taper (from the fits); **KLON DIODES** Ge / Si |
| Big Muff, EHX | 3.47 | **1.41** | **BASS CUT ON** (`fuzz_bpre`): BASS CUT works on the Muff and Face too |
| Big Muff, DIY | 3.53 | – | our Muff circuit at the real knobs is within 1.5 dB of it: nothing needed |
| UA 1176 (all buttons) | 2.34 | – | attack on our 0.1 ms floor: an all-buttons mode is on the list |
| (no data yet) | | | **RAT** = overdrive TYPE 6 (LM308 with its slew and bandwidth limits) |

- The Klon's TONE now sits where the real knob does (fitted 5.45 for a real 5; was 0.93 before the taper).
- The Klon's gain-stage op-amp now swings ±11 V as on the real charge-pump supply (was ±3 V; the sound changes < 1 dB).
- night4 refit all 5 Klon captures with the TYPE pinned to Klon: better or equal on every one (gain-9 Ge 2.75 → 2.36). KLON DIODES picked the wrong diode on 3 of 5: the per-recording input level and the diode threshold trade 1:1, so a joint fit with one input level is next. At GAIN 9 ours has ~5 dB too little gain (the input level ran to its bound). PEDAL_TARGETS.md §7.
- EHX Muff: SUSTAIN and TONE still at 10: that unit is a hotter, brighter Muff version than ours.
- CPU at 48 kHz, one core: Tube Screamer 2.4 %, Klon 6.4 %, RAT 3.7 %.
- Manual (`docs/manual`) updated: TYPE lists Klon / RAT, the new knobs have words and help lines.

## 3. Downloads that need your OK (nothing downloaded)

| Data | Source | Size | Licence | For |
|---|---|---|---|---|
| HarleyBenton Rodent (RAT clone) | ToneTwist, Zenodo 10796378 | 2.91 GB | CC BY-NC | fitting the new RAT type |
| Droop dry inputs | ToneTwist, Zenodo 10455730 | (see record) | CC BY-NC | the chorus fit |
| TS808HW, 121 drive x tone settings | Zenodo 24165365 | 5.1 GB | CC BY 4.0 | the TS knob law over its whole range |
| pOD-set per pedal (Blues Driver, OCD, King of Tone, Zendrive) | Zenodo 15389653 | 1.5–1.8 GB each | CC BY-NC | the Blues / Distort types |
| FuzzyLogic + SillyFuzz | ToneTwist | ~2.5 GB together | CC BY-NC | Fuzz Face (Ge / Si) |
| OptoComp | ToneTwist | 1.91 GB | CC BY-NC | the opto compressor |
| Marshall JVM410H OD1, stated tone settings | ToneTwist, Zenodo 10892012 | (see record) | CC BY-NC | settling the tone-pot tapers |

## 4. Next (my suggestion)

1. Listen to Klon (with both diodes) and RAT: overdrive TYPE 5 / 6.
2. OK the Rodent download → fit the RAT; OK the JVM410H set → tone-pot tapers.
3. (see 9)
4. Pickup loading for the first fuzz (clean-up with the guitar volume): designed, not built.
5. A hotter Muff version; a 1176 all-buttons mode.
6. **DONE at noon (you said yes): LOAD Q is now −1..+1, smooth through 0; checks all OK, audit shows no jump.** Was: The knob audit (night4) found all seven new amp keys act and none clicks, but LOAD Q (`load_q`) jumps 0.9–1.6 dB at its first step up from 0 (0 = the old Q 1.3, the next step = Q 0.3). Nothing saved uses it yet, so it can become a bipolar knob (−1..+1, 0 = exactly the old 1.3, Q = 1.3·4^v), smooth through 0.
7. Matcher guard bands (35 Hz, 18 kHz) so a fit cannot drop the deep bass or the top octave for free; then refit Mark V Crunch, 550 Clean, HT-1.
8. Klon: one joint fit of the five captures with a shared input level (makes KLON DIODES identifiable); check the GAIN pot law (ours ~5 dB short at GAIN 9).
9. A small dual-triode power tube (12AU7 / 12BH7) for the HT-1 and HT-5M (both use one; our TRIODE switch, a strapped pentode, was tried and not kept).
