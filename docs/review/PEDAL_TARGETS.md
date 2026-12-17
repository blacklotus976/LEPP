# Pedal targets: which real pedals each LEPP pedal should cover, and the data to check it against

Written overnight 2026-12-16 (item D of OVERNIGHT_PLAN.md). Nothing was downloaded. Every dataset below that is not on
D:/LEPP_data is listed with its source and size, **awaiting the owner's OK**.

The idea: one LEPP pedal per family (one overdrive, one distortion, one fuzz, ...) should reach every real pedal of that family
with its own knobs and selectors. Real pedals become **targets**: a recorded pedal at known knob settings is a test the LEPP pedal
passes (band loss under 1 dB on held-out playing, like the amps) or fails, and a failure names the part LEPP lacks.
The results of such fits are presets ("Inspired by ..."); the captures and the fitting scripts are never shipped.

The tool already exists: `tests/tools/match_pedal.py` (every selector combination, then CMA-ES on all knobs, held-out test,
band loss / MR-STFT / ESR). **It has never been run on a real pedal yet** (no results anywhere on D:/LEPP_data).

## 1. Disk space (read this before any download)

| Drive | Free | Note |
|---|---|---|
| C: | **3.5 GB** | low: a full build plus the queue6 snapshots may run out. Clean old `build*` logs / `*.inuse_old*` DLLs (mine) before the next big build. |
| D: (USB, GoPro videos + D:/LEPP_data) | 11.6 GB | pOD-set (45.1 GB) does **not** fit. Single ToneTwist sets (1.2–3.0 GB zipped, about 2x unzipped) fit two or three at a time. |

## 2. Data we have (D:/LEPP_data/tonetwist_pedals, ToneTwist AFx, CC BY-NC 4.0)

| Real pedal | Family | Settings recorded | Local size | LEPP pedal that should cover it |
|---|---|---|---|---|
| Ibanez TS9 | overdrive | V050 T050 D050, V050 T050 D100 | 104 MB | BOOST, TYPE Mid-hump |
| DIY Klon Centaur | overdrive | D000 G030 T050 O060, D000 G050 T080 O070, D000 G090 T080 O070, D100 G060 T040 O070, D100 G090 T080 O060 | 209 MB | BOOST, TYPE Mid-hump or Blues (Klon = clean blend + hard-clip; see gaps) |
| EHX Big Muff | fuzz | S050 V100 | 125 MB | FUZZ, TYPE Sustain (Muff circuit) |
| DIY EHX Big Muff | fuzz | 1 setting | 68 MB | FUZZ, TYPE Sustain |
| Landlord Brewers Droop Chorus | chorus | L050 D100 S050, L080 D100 S100 | 1.7 GB | CHORUS (BBD lite / Vintage) |
| UA 6176 / 1176LN limiter | compressor | A100 R100 I040 O070 R100 | 661 MB | OPTO COMP is the wrong kind (1176 is FET); COMP (VCA-like, attack/release/ratio) |

Plus the 11 amp sets (D:/LEPP_data/tonetwist), being fitted tonight by queue6.

## 3. Data that exists, not downloaded (awaiting the owner's OK)

### 3a. ToneTwist AFx, the rest of the analog pedals (Zenodo, CC BY-NC 4.0, 48 kHz)

Source: https://github.com/mcomunita/tonetwist-afx-dataset (record ids below are Zenodo ids; sizes from the record listing).
Paper: Comunità, Steinmetz, Reiss, "Differentiable black-box and gray-box modeling of nonlinear audio effects", arXiv 2502.14405
(also Frontiers in Signal Processing 2025).

| Set (Zenodo id) | Size | Family | Clone of | LEPP pedal | Priority |
|---|---|---|---|---|---|
| HarleyBenton-GreenTint (10796333) | 2.06 GB | overdrive | Tube Screamer | BOOST Mid-hump | low (TS9 already here) |
| Fulltone-FullDrive2 (10794615) | 1.65 GB | overdrive | (FD2, flat-mid TS relative) | BOOST | **high** (second overdrive voicing) |
| HarleyBenton-Rodent (10796378) | 2.91 GB | distortion | ProCo RAT | DIST | **high** (DIST has no real target at all) |
| HarleyBenton-Plexicon (10796359) | 2.98 GB | distortion | "Marshall in a box" | DIST or BOOST Distort | medium |
| HarleyBenton-DropKick (10794776) | 2.99 GB | distortion | Suhr Riot | DIST | medium |
| ElectroHarmonix-MetalMuff (10794659) | 1.28 GB | distortion | Metal Muff | DIST (+ its tight/mid) | medium |
| HarleyBenton-BigFur (10794737) | 2.07 GB | fuzz | Big Muff | FUZZ Sustain | low (2 Muffs here) |
| HarleyBenton-FuzzyLogic (10796322) | 1.27 GB | fuzz | Fuzz Face, germanium | FUZZ Germanium | **high** |
| HarleyBenton-SillyFuzz (10796394) | 1.20 GB | fuzz | Fuzz Face, silicon | FUZZ Classic | **high** |
| Ampeg-OptoComp (10465454) | 1.91 GB | compressor | optical | OPTO COMP | **high** |
| Yuer-DynaCompressor (10796426) | 2.39 GB | compressor | Ross / Dyna Comp (OTA) | COMP | medium |
| Flamma-AnalogComp (10794703) | 1.95 GB | compressor | (OTA style) | COMP | low |
| Mooer-Trelicopter (10796416) | 1.90 GB | tremolo | optical bias tremolo | MOD TYPE Tremolo / HARM-TREM | medium |
| Marshall JVM410H OD1 (10892012) | not listed | amp, **parametric** (knobs swept) | - | the amp itself | **high for the amp**: the only amp set with knob sweeps |
| Digital: MultiDrive Pedal Pro 808 / B-Drive / M-Distortion / F-Fuzz (10901401, 10901417, 10901455, 10901450) | not listed | plugin emulations, parametric | TS808, Blues Driver, Metal Zone, Fuzz Face | BOOST / DIST / FUZZ | low (plugins, not hardware; useful only as knob-sweep shape checks) |

### 3b. Other datasets

| Dataset | Licence | Size | What it has | Use for LEPP |
|---|---|---|---|---|
| **pOD-set**, Parametric Overdrive dataset, https://zenodo.org/records/15389653 (Dal Rì, Stefani, Turchet, Conci, "Morphdrive", DAFx25, pp. 23–30) | CC BY-NC 4.0 | 45.1 GB total; one zip per pedal, 1.5–1.8 GB each; input 45.7 MB | **27 hardware overdrives, each at gain x tone = 6 x 6 = 36 settings**, other knobs flat; 6-min 48 kHz input | the best overdrive target set in existence: every BOOST voicing and its knob law. Download per pedal, not all (D: has 11.6 GB free). |
| **TS808HW conditional dataset**, https://zenodo.org/records/24165365 (Andričević, Hahn, Meisen, Tercan, Univ. Wuppertal, Nov 2026; paper "to be provided") | **CC BY 4.0** (commercial use allowed with credit) | 5.1 GB, one pickle | Ibanez TS808HW, drive x tone = 11 x 11 = 121 settings, ~2 h of DI (4 guitars, 3 pickups, 4 styles), 44.1 kHz float | the TS knob LAW check: does BOOST Mid-hump track drive and tone over the whole range? |
| **EGFxSet**, https://zenodo.org/records/7044411 | CC BY 4.0 | about 5.8 GB | 12 real effects (TS9, Blues Driver, RAT, chorus, flanger, phaser, tremolo, delay, reverbs ...) on single notes, knob settings annotated | modulation and time effects (CHORUS, MOD, DELAY, REVERB); single notes only |
| Kallinen et al., DAFx26, arXiv 2509.15622 | see paper | - | RAT, Duality Fuzz, Boss CS-3 recordings | DIST, FUZZ, COMP |
| Zenodo 3562442 | see record | - | (found earlier; pedal recordings) | check before use |
| Open-Amp / GuitarML Proteus packs, arXiv 2411.14972 | per pack | small | 101 neural pedal captures, some gain-conditioned | **not data**: models. Could only serve as a renderer to make targets; low trust. |
| TONE3000 (NAM / Proteus captures, e.g. TS9) | per capture | small | neural captures | same as above |

## 4. Per LEPP pedal: targets, data, gaps

### BOOST (the overdrive): boost_type Off / Mid-hump / Blues / Distort / Treble; BOOST, DRIVE, ASYM, LEVEL

Targets: TS808 / TS9 / Green Tint (Mid-hump); Klon (KTR); Blues Driver; OCD; FullDrive2; King of Tone; Zendrive; Jan Ray;
Honey Bee; Soul Driven; Silk Drive; Precision Drive; ... the 27 of pOD-set; Rangemaster (Treble).

Data: TS9 x2 and Klon x5 here; TS808HW (121 settings, CC BY 4.0) and pOD-set (27 x 36) out there.

**Gaps found (by reading the knobs, before any fit):**
1. **No TONE knob.** Every target in both big datasets sweeps a tone knob (TS808HW: 11 tone steps; pOD-set: 6 per pedal).
   BOOST cannot follow any of them. Proposed: `boost_tone` (new key, legacy 0 = today's fixed filter, so bit-identical),
   per TYPE the real tone circuit (TS: the active 1 kHz shelf of the TS808; Blues Driver: its passive tilt; Klon: the active treble).
2. **No clean blend.** The Klon is a clean path summed with the clipped path; its GAIN pot is a dual-gang that moves both.
   Proposed: `boost_blend` (legacy 0) or a TYPE "Klon" (a selector value past the end keeps old presets identical).
3. **Blues Driver / OCD / FullDrive voicings**: Blues Driver is a discrete op-amp-less JFET/transistor clipper with its own
   pre/post filters; OCD is a MOSFET-clipped hard-clipper with a HP/LP switch. Only fits will tell whether "Blues" and "Distort"
   cover them. Run match_pedal on pOD's bluesdriver and ocd first (2 x ~1.7 GB).

### DIST: gain, tight, mid, midf, hicut, diode Si/Ge, level, out cap

Targets: RAT (Rodent), DS-1, Metal Zone, Plexicon (amp-in-a-box), DropKick / Riot, Metal Muff.
Data here: **none**. Needed: Rodent (2.91 GB) first.
Gap to check: RAT's FILTER is a sweeping low-pass after the op-amp; `dist_hicut` may be it. The RAT's op-amp slew limit
(LM308) is part of its sound; LEPP_PEDAL_STUDY.md already notes the RAT/DS-1 netlists are not done.

### FUZZ: Classic / Sustain / Germanium; sustain, tone, level, bass cut, clip, asym

Targets: Big Muff (x2 here, + Big Fur), Fuzz Face silicon (Silly Fuzz), Fuzz Face germanium (Fuzzy Logic), Tone Bender.
Data here: 2 Muffs (1 setting each). Needed: FuzzyLogic + SillyFuzz (2.5 GB together).
Gap to check: the Fuzz Face's feel is its **input impedance with the guitar's volume pot** (clean-up when rolled back).
LEPP has the guitar cable/pickup model in the amp (cable_pf, pickup_h); does the FUZZ see it? Needs a check.

### COMP / OPTO COMP

Targets: Dyna Comp / Ross (OTA), Ampeg OptoComp, Flamma, 1176 (FET, here), CS-3.
Data here: 1176 (1 setting). Needed: OptoComp (1.91 GB), Dyna (2.39 GB).
Gap: the 1176's FET has program-dependent release and its own distortion; COMP has a plain release. A fit will show it.

### CHORUS / MOD (Tremolo, Chorus, Flanger, Phaser, Vibrato) / HARM-TREM / VIBE

Targets: Droop (here), CE-2/CE-3, Trelicopter (optical tremolo), EGFxSet's modulation units.
Note: time-varying effects need an LFO-phase-aligned comparison; match_pedal's band loss is fine for the tone,
but the rate/depth must be checked on the envelope (knob_dyn_probe-style). Lower priority than the drives.

### Pedals that LEPP lacks, found in data

| Real pedal in data | Family | Closest LEPP pedal | Add? |
|---|---|---|---|
| Klon Centaur (clean blend + diode clipper, dual-gang gain) | overdrive | BOOST | as a BOOST TYPE (selector value past the end) |
| ProCo RAT (op-amp + LM308 slew, sweeping filter) | distortion | DIST | as DIST circuit; netlist needed |
| Fuzz Face (2 transistors, feedback, input impedance) | fuzz | FUZZ Classic/Germanium | check fit first |
| OCD (MOSFET hard clip, HP/LP) | overdrive/dist | BOOST Distort | check fit first |
| 1176 (FET limiter) | compressor | COMP | a FET mode for COMP, if the fit fails |
| Optical tremolo (Trelicopter) | tremolo | MOD Tremolo | an "Optical" shape, if the fit fails |
| Amp-in-a-box (Plexicon) | distortion | none as a pedal (the amp covers it) | no: the amp does this |

## 5. Plan (each heavy step only when queue6 is idle)

1. Run match_pedal.py on what we have: TS9 (BOOST), Klon (BOOST), Big Muff (FUZZ), Droop (CHORUS), 1176 (COMP).
   This costs nothing to download and tells whether the missing TONE knob already shows on TS9 (T050 only, so maybe not).
2. Owner's OK for downloads, in this order (sizes zipped; D: holds ~11 GB):
   - TS808HW pickle 5.1 GB (CC BY 4.0) — the knob-law check for BOOST + tone;
   - ToneTwist Rodent 2.91 GB (DIST has no target at all);
   - ToneTwist FuzzyLogic 1.27 GB + SillyFuzz 1.20 GB;
   - pOD-set per pedal, 1.5–1.8 GB each: bluesdriver, ocd, kingoftone, zendrive first;
   - ToneTwist OptoComp 1.91 GB;
   - ToneTwist JVM410H OD1 (parametric amp; size to read off the record).
3. Add `boost_tone` behind a new legacy-0 key, then fit TS808HW's 121 settings with one knob mapping (not 121 separate fits):
   the knob law is the target, not one setting.

## 6. Night log 2026-12-16 (pedal implementation audit + first real-pedal fits)

**What each BOOST type really is (read from AmpCorePedals.h):**
| TYPE | DSP | Filters | Verdict |
|---|---|---|---|
| Mid-hump | TsCore: the TS808 clipping stage (Yeh/Abel/Smith feedback-diode ODE, tabulated) | the 720 Hz ground-leg high-pass only | circuit-exact clipper, but **the TS808 tone stage was missing** (now added, below) |
| Blues | ADAA tanh with a fixed 0.15 bias | **none** | a waveshaper, not a Blues Driver: no pre/post EQ, no JFET/transistor stages |
| Distort | ADAA hard clip | **none** | a waveshaper: no RAT/DS-1 op-amp gain filter, no tone |
| Treble | Rangemaster circuit (CircuitFx, Ebers-Moll) | the circuit's | circuit-exact |

**First fit (TS9, drive 5 / tone 5, old DLL):** our overdrive (Mid-hump) trained to 4.11 dB, our DIST to 1.29 (test 1.14, bare DI 6.20).
DIST won by imitating the real Tube Screamer: TIGHT 677 Hz (the TS's 720 Hz mid-hump), HIGH CUT 2.4 kHz (the TS tone stage's low-pass), input -10.7 dB.
So the missing tone stage is the main error of our TS, not the clipper.

**Fix built tonight (behind a legacy-0 key, waits for the build after the queues):** `boost_tstage` TONE STAGE (None = as before / Circuit) and `boost_tone` TONE 0..10.
The TS808 tone stage from its netlist (cushychicken.github.io tube_screamer.asc, traced with scratchpad asc_nets.py): Vclip -1k- P (0.22 uF and 10k to ground) = op-amp IN+;
20k linear TONE pot between IN+ and IN-, wiper to ground via 0.22 uF + 220 ohm; 1k feedback. Closed form (2nd-order) checked against a full nodal solve: 1e-12 dB.
Response: TONE 5 = -3 dB at 723 Hz, -13 dB at 3.3 kHz; TONE 10 = flat to ~3 kHz; TONE 0 = -10 dB at 1 kHz. Normalised to keep the 1 kHz level at TONE 5.
Code: `TsTone` + `OverdriveT` (AmpCorePedals.h): Overdrive::process untouched (bit-identity rule), the DLL's od uses OverdriveT (+ the 88.2 kHz rate need).

**Still missing (implementations):**
- Klon: **now built** (below).
- Blues Driver, RAT, DS-1: no netlists in the repo; Blues/Distort are waveshapers. pOD-set has the Blues Driver (1.6 GB) to check against.
- Droop Chorus: its dry inputs are in ToneTwist's separate dry-input set (Zenodo 10455730, size to read off the record): **download needs the owner's OK**.

**Klon built (TYPE 5 "Klon", 02:00–03:00; waits for the night2 build):**
- Netlist read from the General Guitar Gadgets Klon replica schematic image (2014-09-10, values = the original): buffer; gain stage IC1b (R6 10k ∥ C5 68n into IN+, the 100k dual-gang
  GAIN pot gang b, R10 2k, R11 15k ∥ C7 82n, feedback R12 422k ∥ C8 390p: gain 4.6..25.8); C9 1u, R13 1k, two 1N34A to ground, C10 1u, R16 47k ∥ (C11 2.2n + R15 22k) into the sum;
  low path R7 1k5 / C16 1u / R19 15k; clean path R5 5k1 ∥ C4 68n, R8 1k5, C6 390n + R9 1k, gang a, R17 27k ∥ (R18 12k + C12 27n); summing amp R20 392k ∥ C13 820p;
  active TREBLE (R21 1k8, 10k linear, R23 4k7, C14 3.9n, R22/R24 100k).
- DSP: each linear network solved by trapezoidal companions, then turned into exact state-space matrices probed from that same solve (front: 8 states, block diagonal 5+3;
  clipper: 3 states); IC1b's swing limited smoothly at about ±3 V (9 V single supply); the Ge pair (Is 200 nA, n 1.3) by bracketed Newton from an extrapolated start
  (2.0 iterations a sample), the bracket cut at the diode's own bound only when slow; current then taken as (p − vD)/k so it can never run away. 176.4 kHz and up.
- Knobs: DRIVE = GAIN (both gangs: clean falls as gain rises), TONE = TREBLE, BOOST = level. ASYM and LEVEL inert for Klon (the UI says why). Matched level: DRIVE 5 sits
  where the TS does at DRIVE 5 (+3.0 dB over bypass on a 0.5-peak chord). DRIVE and TONE glide (networks rebuilt every 16 samples while they move).
- Checks (scratchpad klon/): small-signal response vs an independent MNA solve with ideal op-amps (klon_mna.py): within 0.03 dB at GAIN 5 and 10, 0.10 dB at GAIN 0
  (the diodes' own small-signal conductance, which the MNA leaves out); fast path vs generic solve: 9e-8 max difference on a 0.94-peak signal; loud inputs at GAIN 10:
  stable (a first version blew up when Newton crawled down an exponential: fixed by the bound and the KCL current).
- Shape (GAIN 10, TREBLE 5): +34 dB at 1 kHz, hump 1–1.5 kHz, 50 Hz 24 dB lower — the Klon's known mid push; GAIN 0: nearly flat (the clean path).
- CPU: 6.2% of one core at 48 kHz vs 2.2% for the TS (machine loaded by queue6; was 18% before the state-space form). **To-do:** modal form or float SIMD for the front.
- Night2 refits the Klon captures with od types 1..5 (the matcher now sweeps TYPE), so the Klon type meets its own pedal there.

**pedq1 Klon results so far (old DLL, best = our DIST each time):**
| Setting | TEST band dB | bare DI | notes |
|---|---|---|---|
| DGe G030 T050 | 2.49 | 5.34 | HIGH CUT at its 2 kHz floor |
| DGe G050 T080 | 2.15 | 6.44 | |
| DGe G090 T080 | 3.34 | 9.59 | |
| DSi G060 T040 | 2.15 | 7.24 | HIGH CUT at its 2 kHz floor |
| DSi G090 T080 | 3.14 | 10.56 | MR-STFT 3.29 |
DIST hits its HIGH CUT floor on two settings: the Klon's treble falls further than DIST can follow — another reason for the circuit.

**RAT built (TYPE 6 "RAT", 02:20–02:45; rides the night2 build too):**
- Values as ElectroSmash's ProCo RAT analysis lists them: 22 nF / 1M input (7 Hz), LM308 non-inverting, DISTORTION 100k log ∥ 100 pF, legs 560 R + 4.7 uF and 47 R + 2.2 uF
  (gain to 2128 above ~1.5 kHz); 4.7 uF, 1k, 1N914 pair (Is 2.52 nA, n 1.75); FILTER 1k5 + 100k linear into 3.3 nF; JFET buffer as unity.
- The LM308 as its macro-model: Vout' = w (V+ − V−) with GBW 1 MHz (backward Euler: stiff-safe), the step limited to the 0.3 V/us slew rate, the output to ±3.5 V.
  At full DISTORTION the band ends near 500 Hz (1 MHz / 2128): the RAT's own darkening at high gain, which a waveshaper cannot give.
- Knobs: DRIVE = DISTORTION (log taper), TONE = FILTER (10 = open/brightest), BOOST = level; ASYM/LEVEL inert (UI says why). Matched ×0.192: DRIVE 5 = TS DRIVE 5 level.
- Checks (scratchpad klon/rat_check.cpp, rat_mna.py): small-signal response vs an independent closed-form solve with a single-pole op-amp: within 0.1 dB to 2 kHz,
  0.6 dB at 8 kHz (backward Euler on the closed-loop pole); loud: stable, op-amp on its rails, out peak 0.65 V (the 1N914s).
- CPU 3.7% of a core after the state-space form (7.9% with the generic solve; fast vs generic: 1e-12). Data to fit it: ToneTwist HarleyBenton-Rodent (2.91 GB, CC BY-NC) — **needs the owner's OK**.

**Big Muff (ToneTwist ElectroHarmonix-BigMuff S050 V100, old DLL):** our FUZZ (Muff type) TEST 3.47 dB (bare 24.40), but it took SUSTAIN 10 and TONE 10
(the real knobs: sustain 5) — both on their limits. Our Muff is darker and less driven than the real one at the same knob: a sustain-taper / tone-stack check
for the FUZZ is next (ESR 0.998: phase not matched either).

**Big Muff, resolved (02:35, muff_probe.py: long-term 1/3-octave spectra, level-normalised, 60 Hz–8 kHz):**
- DIY Muff (GuitarML; Vol 6, Tone 2, Sustain 5): our Muff circuit AT THE REAL KNOBS (sustain 5, tone 2, input −6 dB) is within **1.50 dB rms** of it.
  The circuit is right for this build; the matcher's frame metric (3.53 for FUZZ vs 3.48 for DIST) hides that. Left: ours −2 dB below 250 Hz, +2 dB above 4.5 kHz.
- EHX Muff (Wright et al. 2019 unit; Sustain 5, Volume 10, tone not stated): even at sustain 10 / tone 10 ours has +8.6 dB at 71 Hz, +6 dB at 89 Hz, −2 dB at 0.6–2 kHz.
  A different Muff version (coupling caps), not a wrong circuit. Our FUZZ's BASS CUT was inert on the Muff and Face types: **a knob we miss**.
- Built: `fuzz_bpre` BASS CUT ON (Classic = as before / All types): the Muff and Face get BASS CUT as a high-pass at their output (before a saturating fuzz it barely
  shows: −0.1 dB, the fuzz restores the level; after it: −4.8 dB on an 82 Hz note at 200 Hz). `FuzzT` twin, Fuzz::process untouched (bit-identical with the key at 0,
  all three types, checked). New key in kLegacyLevelKeys, fillAmpDefaults, LEGACY, kAmpMeta; UI inert rules + reasons. Refit the EHX Muff with it after night2.

**1176LN (UA-6176, A100 R100 I040 O070 RAll = all-buttons):** our COMP TEST 2.34 dB (bare 4.05, ESR 0.027): ratio 5.9, knee 22 dB, attack at its 0.1 ms floor,
release 824 ms. The all-buttons mode's odd ratio and fast attack hit our floor; an "all buttons" (FET, program-dependent) mode is a knob we miss in COMP.

**Night2 refits (new DLL: od TYPE 1..6 + TONE STAGE + TONE, 4 workers, D:/LEPP_data/match_pedal2):**
| Capture | Before (pedq1, old DLL) | Now: TEST band dB | Won with | bare DI |
|---|---|---|---|---|
| TS9 V050 T050 D050 | 1.14 (our DIST) | **0.45** | od Mid-hump + TONE STAGE Circuit: DRIVE 4.26, TONE 5.74, BOOST 4.40, in −7.4 dB | 6.20 |
| TS9 V050 T050 D100 | 1.03 (our DIST) | **0.65** | od Mid-hump + TONE STAGE: DRIVE 8.31, TONE 4.31, in −4.2 dB | 7.96 |
| Klon DGe G030 T050 | 2.49 (our DIST) | **0.60** | od Klon: DRIVE 1.33, TONE 0.93, BOOST 9.75, in +7.0 dB | 5.34 |
The TS now fits as its own circuit (DIST no longer wins), and its knobs land near the real ones (DRIVE 4.3 / 8.3 for real 5 / 10, TONE 4.3–5.7 for real 5).
Klon: its MR-STFT (10.6) is high because the real Klon has ~9 dB more above 10 kHz (signal, not hiss: it follows the playing); the band loss ends at 14 kHz.
Its TONE lands at 0.93 for a real 5: our treble stage may be brighter at mid travel than the DIY build (pot taper?), check against the T080 settings.
| Klon DGe G050 T080 | 2.15 (our DIST) | **1.05** | od Klon: DRIVE 5.66, TONE 4.45, BOOST 2.33, in +6.8 dB | 6.44 |
TONE: real 5 → ours 0.93, real 8 → ours 4.45. An audio (A) taper gives 10 % of the track at half travel and ~40 % at 80 %: these two points sit right on it,
so this DIY build's TREBLE behaves like an A10K (GGG's replica lists 10k linear; the original's part is not documented that I could find).
The fit is not hurt (it just turns TONE), only the knob's feel. Klon is new tonight (no saved preset can use TYPE 5), so if the last three settings agree
the Klon TONE can take an audio taper directly. Decide after night2.
| Klon DGe G090 T080 | 3.34 (our DIST) | **2.81** | od **Mid-hump** (TS) + TONE STAGE: DRIVE 9.33, TONE 8.97, in −3.5 dB | 9.59 |
At gain 9 our Klon type lost the START grid to the TS type (match_pedal fits only the best-starting type per pedal), so how far the Klon type
itself gets there is unknown: after night2, refit that setting with TYPE forced to 5.
| Klon DSi G060 T040 (silicon diodes) | 2.15 (our DIST) | **1.13** | od Klon: DRIVE 7.52, TONE 0.17, BOOST 8.79, in −0.3 dB | 7.24 |
Our Klon has the Ge pair only, yet it wins on the Si build too (DRIVE up to 7.5 for a real 6 makes up the Si diodes' higher threshold).
TONE again lands low (0.17 for a real 4; an A taper gives ~0.5): a third point for the audio-taper reading. A diode choice (Ge / Si) for the Klon is a knob we miss.
| Klon DSi G090 T080 | 3.14 (our DIST) | **1.55** | od Klon: DRIVE 9.69, TONE 2.52, BOOST 7.65, in +4.4 dB | 10.56 |
**Klon TONE audio taper (built in night3, 05:29):** split = (10^(2·TONE/10) − 1) / 99. night3's od_newtypes_check: old types bit-identical, Klon centroid vs TONE
0: 301, 2.5: 305, 5: 318, 7.5: 369, 10: 650 Hz (the brightening now sits in the top third of the knob, as on the real build).
Level slip found by that check: the level normalisation measured at TONE 0.5 of the knob, now a darker split, so night3's DLL plays the Klon ~4 dB hotter.
Fixed in source after the build (05:40): normalise at the old split (0.8517 on the knob = half the track) and kMatch 2.63 → 3.18, so DRIVE 5 / TONE 5 sits at
the TS's DRIVE 5 level again (+3.03 dB on the loud chord, klon_lvl). The night3 Klon refit runs on the hot DLL: its BOOST / in_db absorb the 4 dB, TONE is unaffected.
Night3 Klon refit (taper DLL): G030 T050 0.60 dB with the Klon type, **TONE 5.45 for the real 5** (was 0.93): the taper puts the knob where the real one is.
G050 T080: 1.49 dB with the TS type: a bug in my top=2 (it took the two best-starting selector COMBOS, both TS ones differing only in LEVEL), so the Klon type
was never fitted there (it had 1.05 in night2). Fix: distinct by TYPE; a Klon-only rerun (only=boost_type:5) after night3.
**EHX Big Muff with BASS CUT ON (night3, 05:52):** TEST **1.41 dB** (was 3.47): Muff type, BASS CUT ON = All types, BASS CUT 162 Hz, in −7.1 dB.
The missing bass cut was most of the miss. SUSTAIN and TONE still sit at 10 (their limits): this unit is brighter and more driven than our Muff at any knob,
so a hotter / brighter Muff version (the later EHX revisions' values) is the next circuit step, not a knob range.
Rail check (05:15): the Klon's IC1b runs on the charge pump's +18 / −9 V around Vb 4.5 V (pagesversarticles / Coda Effects analyses: "V2+ (18V)"),
so ~±11 V of swing, not the ±3 V I had modelled. Changed (`KLON_VRAIL` 11, a compile-time test hook in AmpCorePedals.h). Effect measured with
scratchpad klon/klon_hf.cpp (82 + 123 Hz, GAIN 5/9/10, 0.1 and 0.5 peak): ≤ 0.9 dB in any band, the level ≤ 0.04 dB: the gain stage's bass cut
(C7 82n / R11 15k, 130 Hz) keeps low notes far under 3 V, and the diodes set the level. Correct physics, tiny effect; rides the next build.

## 7. DSP architecture we miss (pedal side), ranked by what it costs the sound

1. **Pickup ↔ first-pedal loading.** CABLE/PICKUP (cable_pf, pickup_h, load_k) is a fixed RLC low-pass ahead of every pedal, loaded by a fixed LOAD kΩ.
   A real fuzz (Fuzz Face ~10 kΩ input, Tone Bender, Rangemaster) loads the pickup itself: its input impedance changes with the signal (the transistor's base current),
   which is the "clean-up with the guitar volume" feel. Fix: put the pickup's Thevenin source (coil R + L, cable C, the guitar's volume pot) inside the circuit's DK
   netlist as its source (NlDk needs an inductor companion: trapezoidal, same as the capacitor). Only for the circuit pedals that sit first. Behind a new key.
   Design note (02:40, not built): an inductor's trapezoidal companion has the capacitor's form (i = G v + h, G = T / 2L) but its own history rule
   (h' = i + G v, against the capacitor's h' = -(2 G v + h)); NlDk's per-sample state update is one AVX loop over all capacitors, shared by the Treble booster,
   Muff and Face. So: a separate inductor list updated after that loop (the capacitor loop untouched, so existing pedals stay bit-identical), and a
   `fuzz_pickup` key (0 = as now). The coil at 1 kHz is ~16 kOhm of reactance against the Face's few-kOhm input: the darkening and the clean-up both come from it.
2. **Guitar VOLUME pot as a knob.** Same netlist: the volume pot (500k log) and the treble-bleed option between pickup and the pedal. Today a lower input level is
   only a gain, so a fuzz cannot clean up the way the real one does. Data: none of ours has volume roll-back; the Kallinen et al. DAFx26 set might.
3. **Op-amps in the solver.** NlDk (AmpCircuit.h) has no op-amp element, so the Klon and the RAT were built tonight as hand-partitioned networks around ideal/macro
   op-amps. A nullor (ideal) and a macro-model op-amp (GBW, slew, rails) element in NlDk would let the TS, Klon, RAT, DS-1, Blues Driver share one solver.
4. **Blues Driver, DS-1, OCD, Metal Zone as circuits.** The Blues/Distort types are waveshapers with no pre/post filters; fits (pOD-set Blues Driver, OCD) will tell
   how far off. The BD-2's discrete op-amps and the Metal Zone's active EQ need netlists first.
5. **Mono pedals.** Every drive pedal sums L+R to mono; correct for drives, but the chain then cannot keep a stereo source in front of a drive (low priority).
6. **Power-supply sag in pedals.** 9 V pedals (a dying battery, the Fuzz Face's "sputter") have no supply model; a VOLTAGE knob is a common feature of modern fuzzes.
7. **Speed.** Klon 6.4% and RAT 3.7% of one core at 48 kHz (TS 2.4%): the next step is float SIMD across the 4x oversampled block, or a modal (diagonal) form of the
   front matrices.

## 7. Klon refit with the TYPE pinned (night4, 2026-12-16 10:17–10:27, build with the Klon level fix + KLON DIODES; D:/LEPP_data/match_pedal4)

| Capture | night2 | night3 (top2) | night4 (Klon only) | TONE fit (real) | DIODES picked | in_db |
|---|---|---|---|---|---|---|
| DGe G030 T050 | 0.60 | 0.60 | **0.58** | 5.41 (5) | Ge ✓ | +6.6 |
| DGe G050 T080 | 1.05 | 1.49 (TS) | **1.03** | 8.24 (8) | Ge ✓ | +6.8 |
| DGe G090 T080 | 2.81 (TS) | 2.75 (TS) | **2.36** | 7.00 (8) | Si ✗ | +12.0 (the bound) |
| DSi G060 T040 | 1.13 | 1.11 | **1.09** | 1.85 (4) | Ge ✗ | −0.8 |
| DSi G090 T080 | 1.55 | 3.50 (TS) | **1.55** | 6.56 (8) | Ge ✗ | +3.7 |

- The Klon type now wins or ties on all five; TONE lands near the real knob on the Ge captures (the audio taper works).
- **KLON DIODES is not identifiable this way:** it picked the wrong diode on 3 of 5. Cause: the input calibration `in_db` is free per recording, and a
  diode's clipping threshold and the input level trade almost 1:1 (Si clips ~2x higher ≈ 6 dB; the Si captures took in_db 4–7 dB lower with Ge diodes:
  the same result). Only the knee shape is left to tell them apart, and it is weak in a band loss.
  Fix (after the queues): fit the five Klon captures JOINTLY with ONE in_db (same rig, same session), then the diode switch must explain the level
  difference. Expect the Si captures to pick Si.
- **G090 wants more drive than we have:** with DRIVE 9.6, in_db ran to its +12 dB bound (the Ge captures at gain 3/5 sit at +6.7), i.e. ours has ~5 dB
  less gain at the top of the GAIN pot than the real one. Our level vs DRIVE: −1.9 / +3.4 / +5.9 / +9.7 / +16.4 dB at 0 / 2.5 / 5 / 7.5 / 10. Check the
  gain pot law of the dual-gang (100 k B) against the schematic before changing anything (new key if it changes the sound).
- 10:58 gain-pot check: ours is the linear (B) law of the 100 k dual-gang (AmpCorePedals.h KlonCore::setup: Rtop = P·g, Rbot = P·(1−g), the clean-blend gang the same),
  as the published analyses give it. The fitted DRIVE for real 3 / 5 / 9 is 1.4 / 5.6 / 9.6 (+5 dB of input): ours is too hot at 3 and too weak at 9, which a
  single taper change cannot fix both ways, AND each capture's in_db was free. Do the joint fit (one in_db) first; only then judge the pot law.
