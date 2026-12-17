# LEPP: pedal and amp checklist (2026-12-16)

Status of every pedal against real hardware, and what each still needs. Tick the boxes as you check them.

**What the numbers mean.** Each score is the band score on a take that was never used for fitting, in dB rms
over third octaves; lower is closer. Under about 1 dB is very close, 1–2 dB is close, and over 3 dB the
difference is clearly audible.

## A. Serious pedals: checked against real recordings (5 of 59)

| ✓ | Pedal | Real unit(s) used | Score | What is still open |
|---|---|---|---|---|
| [ ] | OVERDRIVE (Tube Screamer type) | Ibanez TS9 ×2 settings | 0.45 / 0.65 | TS808, Green Tint, other makers: no data on the stick yet |
| [ ] | OVERDRIVE (Klon type) | DIY Klon ×5 (germanium + silicon) | 0.58–2.36 | joint fit (diode switch); ~5 dB short at GAIN 9 |
| [ ] | FUZZ (Muff type) | EHX Big Muff, DIY Big Muff | 1.41 / 1.5 | only one setting each |
| [ ] | COMP | UA 1176LN ×1 | 2.34 | no FET mode (attack at its floor) |
| [ ] | DIST / OVERDRIVE RAT type | Harley Benton Rodent ×7 (incl. Solo/Turbo) | running | first fit about 18:00 |
| [ ] | FUZZ (Face types) | Harley Benton FuzzyLogic (Ge) + SillyFuzz (Si) | running | first fit about 18:00 |

## B. Serious pedals with a real counterpart, NOT yet checked (no data here yet)

Free data exists for those marked ★: download one at a time, because D: has about 5 GB free.

| ✓ | Pedal | Real classics it should become | Data |
|---|---|---|---|
| [ ] | CHORUS | Boss CE-2/CE-3, Droop | ★ Droop: here, not fitted |
| [ ] | OPTO COMP | Ampeg OptoComp, LA-2A style | ★ ToneTwist OptoComp 1.91 GB |
| [ ] | COMP (OTA) | Dyna Comp / Ross | ★ ToneTwist Dyna 2.39 GB |
| [ ] | OVERDRIVE (more makers) | TS808, Blues Driver, OCD, King of Tone, Zendrive | ★ TS808HW 5.1 GB; pOD-set 1.5–1.8 GB per pedal |
| [ ] | DIST (more) | DS-1, Metal Zone, Metal Muff | ★ ToneTwist Metal Muff 1.28 GB; others need netlists |
| [ ] | FUZZ (more) | Tone Bender, Big Fur | ★ ToneTwist BigFur 2.07 GB |
| [ ] | PHASE | MXR Phase 90 | EGFxSet (single notes) |
| [ ] | T-ZERO FLANGE | EHX Electric Mistress, MXR flanger | EGFxSet |
| [ ] | VIBE | Uni-Vibe | none found yet |
| [ ] | ROTARY | Leslie 122/147 | none found yet |
| [ ] | WAH | Cry Baby, Vox V847 | none found yet |
| [ ] | ENV FILTER | Mu-Tron III | none found yet |
| [ ] | OCTAVE / PITCH / HARMONY / DROP | Octavia, Whammy, POG | EGFxSet partly |
| [ ] | RING MOD / FREQ SHIFT | Moogerfooger, Bode | none found yet |
| [ ] | TAPE ECHO / BBD DELAY / DELAY / REVERSE | Echoplex, Space Echo, DMM, Carbon Copy | EGFxSet (delays) |
| [ ] | REVERB / ROOM / SHIMMER | Fender spring, plates, BigSky | EGFxSet (reverbs) |
| [ ] | TREMOLO in HARM-TREM, AUTO-PAN | Fender harmonic trem, optical trem | Trelicopter (ToneTwist) |
| [ ] | LADDER | Moog ladder filter | maths reference (no pedal data needed) |
| [ ] | CRUSHER | bitcrushers | no real reference needed |
| [ ] | TALK BOX / ACOUSTIC | Heil talk box, acoustic sim | none found yet |
| [ ] | GATE / BOOST / VOLUME / SWELL / TUNER / LOOPER | utilities | behaviour checks only |

## C. Free / creative pedals: no single real unit to match (22)

Checked only for clicks, levels, CPU and "does it sound good". You can put these aside and focus on A and B.

SINH-Z · DOPPLER · FOLD · HARMONIC · Z-PLANE · LORENZ · GLITCH · GRAIN · SPECTRA · STRING · CORRUPT ·
UNDERTONE · BELLS · SLEIGH · CROONER · SNOWFALL · FROST · DRUMS · ENGINE · RPM · TRÄNEN REGEN · MOD (generic)

## D. Amp: checked against real amps

| ✓ | Amp | Best score | What is open |
|---|---|---|---|
| [ ] | Mesa Mark V Extreme | 1.38 | – |
| [ ] | Mesa Mark V Clean | 1.40 | – |
| [ ] | Mesa 550 Burn | 1.42 | – |
| [ ] | Mesa 550 Clean | 1.53 | MR-STFT worse after the guarded refit |
| [ ] | Ibanez TSA15 | 1.58 | a ~10 dB mid hump: needs its own stack (active mid?) |
| [ ] | Mesa 550 Crunch | 1.77 | – |
| [ ] | Mesa Mark V Crunch | 2.01 | MR-STFT worse after the guarded refit |
| [ ] | Blackstar HT-5M | 2.48 | small-triode power stage: SMALL TRIODE refit running |
| [ ] | Engl RetroTube 50 | 2.46 | soft notes too dark |
| [ ] | Fender Blues Jr | 1.99 / 2.51 | ours darkens with level |
| [ ] | Blackstar HT-1 | 3.58 | small-triode power stage: SMALL TRIODE refit running |
| [ ] | SUPER presets vs NAM captures (EVH 5150 4.84, Peavey 5150 3.49, LBX-S 3.03 … AC30 6.20) | 3.0–6.3 | refit as candidates with the new parts (overnight) |
| [ ] | Blind listening kit `demo/ab_kit4` (12 pairs) | – | **your ears**: never scored |

## E. Amp architecture: circuits real amps use that we do not model yet

| ✓ | Missing piece | Real amps that need it |
|---|---|---|
| [x] | Small dual-triode power stage (SMALL TRIODE, built today) | Blackstar HT-1/HT-5, Vox AC4, small Fender/Gibson amps |
| [ ] | Single-ended class A power stage (one tube, no push-pull) | Fender Champ, Vox AC4, Gibson GA-5 |
| [ ] | Cathode-follower tone-stack driver as its own stage | Marshall JCM800/Plexi, 5150 |
| [ ] | Active / Baxandall / James stacks, active mid | Ampeg SVT, Ibanez TSA, Peavey, Mesa graphic |
| [ ] | Long-tail vs cathodyne vs paraphase phase inverter, continuous | Fender tweed, Vox, Marshall |
| [ ] | Tremolo / vibrato in the amp (bias / optical / harmonic) | Fender Vibrolux, Magnatone, Vox |
| [ ] | Solid-state and hybrid power (op-amp / transistor clipping) | Roland JC-120, Peavey Bandit, Marshall Valvestate |
| [ ] | Germanium / transistor preamps | Sunn, Kustom, early transistor amps |
| [ ] | Loop-style post-power effects (reverb tank driven by a tube) | Fender spring reverb in the amp |
| [ ] | Power-amp feedback with a variable DEPTH network | Mesa, Peavey 5150 |

## F. Range pass 2026-12-16 evening (uncommitted; all checks ok: 0 differ, 0 clicks, 59/59, ui, determinism)
- OD DRIVE 0..20 (10..20 = gain mod: TS Rf law continues, RAT pot to 1M); fuzz BASS CUT down to 10 Hz; OD TONE 0..12 (RAT filter cap shrinks past 10); TONE STAGE "All types" (2). Fitter in_db +-24.
- RAT (Rodent, 7 settings, best across runs): 4.85 -> 4.07 dB. Full distortion still pins DRIVE 20 / in +24: needs more gain. Tone-closed 5.52: too bright still.
- Fuzz Face (FuzzyLogic Ge / SillyFuzz Si): ~5.1 / ~4.9 dB, unchanged by range. The fit avoids our Face circuit -> rebuild the Fuzz Face circuit (next).
- Fitter is noisy run to run (+-0.5 dB per setting): keep best per setting; consider more starts.

## G. Fitter fixes 2026-12-16 night (tests/tools/match_pedal.py, uncommitted)
- Bug 1: the ToneTwist takes start 2 s after the dry file; slices read only 0.1 s past the lag -> every training slice was 0.6 s (1 frame). Fixed (read past the lag); 16 slices.
- Bug 2: pauses (dry silent, real pedal hiss / hum only: 4-21 % of frames) counted as huge errors (35-37 dB on nam / prvt-gtr). Now left out (train and test, gated on the dry level). MR-STFT still counts them (to do).
- Results (band dB, test): RAT 4.85 -> **2.15** (all 7 on our RAT circuit, 1.82-2.51). Fuzz Face Ge 5.1 -> **3.5** (fit picks our Big Muff); Fuzz Face Si 5.0 -> **4.75** (our Face circuit, sustain pinned 10). -> rebuild the Fuzz Face circuit. in_db near +24 on the RAT: widen.
- Amps not affected (their lags are under 60 samples).

## H. Stock Fuzz Face 2026-12-17 (uncommitted; all checks ok)
- Old Face (type 2, kept word for word): Q2 collector load 11k + 680k (real 470 + 8k2), FUZZ pot backwards. New TYPE 3 Face Ge (AC128) / 4 Face Si, Dallas-Arbiter values; outScale 0.008 (0.8 was +40 dB).
- FuzzyLogic (Ge): 3.5 -> **1.58 dB** (1.67 / 1.56 / 1.52), all on Face Ge.
- SillyFuzz (Si): 4.18 -> **3.75 dB** (3.96 / 3.75 / 3.55) with Si hFE 120. The real unit: BC108C (hFE 420-800), "gated", sputtery (bernardduur.blogspot.com teardown). Open: high hFE + the bias sputter; the band loss barely sees sputter. FUZZ knob law: fits put real 5 at ~1.5 (taper?).
- (12-17 noon) Face BIAS (fuzz_asym on types 3/4: Q2 load 8k2 x 8^bias) + Si hFE 500 (BC108C): SillyFuzz 3.75 -> **3.21 dB** (3.34 / 3.19 / 3.10); BIAS fits 0.20-0.21 on all three (Q2 load ~12k). ESR still ~0.92: the waveform (the sputter itself) is not matched yet.
