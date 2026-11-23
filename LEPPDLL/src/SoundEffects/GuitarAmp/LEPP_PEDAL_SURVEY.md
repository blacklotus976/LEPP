# LEPP-Amp: what we have, what is missing, the papers, and how efficient each part is

2026-11-17. CPU numbers are `pedal_audit cpu` and `pedal_audit perf` at 48 kHz, one core, block 64, the pedal's own cost (floor subtracted).
Sources marked **[checked]** were found and read as search results on this date. Those marked **[memory]** are from memory and must be looked up before they are cited in anything we sell.

## 1. What a chorus is

A chorus makes one player sound like several. The same voice is copied, each copy is delayed by a few milliseconds (5 to 30 ms), and the delay of each copy is moved slowly by an LFO.
Two things follow from that:

* **Different time.** A copy that is 12 ms late is no longer in step with the dry sound; added together they comb-filter and thicken.
* **Different pitch.** A delay that moves is a Doppler effect: pitch ratio = 1 - d(delay)/dt. A sine of rate f and swing S bends the pitch by up to 2 pi f S (0.8 Hz, 3 ms: 26 cents). Real ensembles are never exactly in tune with each other; this reproduces that.
* **Different angle.** Each copy is panned to its own place. This is the "same voice, same time, different angles" idea: yes, that is the stereo chorus. The Dimension D and the Juno-60 chorus put the left and right delays in antiphase (one grows while the other shrinks), so the two ears never hear the same copy.

Done in LEPP: `CHORUS` (`pedals::Chorus`, `AmpPedals2.h`): 1 to 4 voices 360/V degrees apart, WIDTH sets the left/right angle, cubic Lagrange interpolation, sine or triangle LFO, Hi-Fi or BBD-style input filter. The older MOD pedal still has its own chorus (linear interpolation, one phase per voice, no width control).

## 2. The inventory (42 slots)

| Group | Pedals in LEPP-Amp |
|---|---|
| Dynamics | comp (log-domain, soft knee), noise gate (pedal) and the amp's gate with hold and release, clean boost, volume, swell |
| Drive | overdrive (Tube Screamer / Blues Breaker / hard), **DIST (new)**, fuzz, wavefolder FOLD, harmonic (Chebyshev), f(x), Z-plane, sinh(z), bit crusher, corrupt |
| Filter | wah (LFO and auto), envelope filter, talk box, acoustic simulator |
| Modulation | MOD (tremolo, phaser, chorus, flanger, vibrato), **CHORUS (new)**, Uni-Vibe, rotary, harmonic tremolo, ring modulator, Lorenz LFO |
| Pitch | whammy, harmony, DROP (chord shift), octave (down, down 2, up), shimmer |
| Time | delay (4 taps), tape echo, reverse delay, reverb (Freeverb types, Dattorro plate), glitch, granular, spectral freeze, string resonator |
| Amp / cab | 6 amp models, interacting tone stack (Yeh and Smith), tube stage option (Koren), power amp, FMV stack, cabinet filter model with 2 mics and a room, IR cabinet (partitioned convolution) |
| Utility | tuner (YIN), Doppler |

## 3. What we do not have

Ordered by how much a guitarist would miss it.

1. **Spring reverb.** The sound of every Fender amp; it is a chirping dispersive allpass chain, not a reverb tank. Papers: Abel, Berners, Costello & Smith, DAFx-06 (*Spring reverb emulation using dispersive allpass filters in a waveguide structure*) **[memory]**; Valimaki, Parker & Abel, JAES 58(7/8) 2010 (*Parametric spring reverberation effect*) **[memory]**.
2. **Looper** (a phrase recorder with overdub). A pedal, not an algorithm; the engine has the buffers.
3. **Analog (BBD) delay and BBD chorus with the real circuit**: the companding, clock noise and the clock-dependent filters. Raffel & Smith, DAFx-10, *Practical modeling of bucket-brigade device circuits* **[checked]**; an entry in the DAFx archive, *A Combined Model for a Bucket Brigade Device and its Input and Output Filters* **[checked: title only, authors not in the result]**.
4. **Through-zero flanger** (a second, fixed delay so the sweep passes through the dry signal). Needs a second delay line; the maths is in Dattorro 1997 **[checked, cited in the existing references]**.
5. **Opto and FET compressors** (the LA-2A's slow, programme-dependent release; the 1176's fast attack). We have the clean Giannoulis log-domain design only. Giannoulis, Massberg & Reiss, JAES 60(6) 2012 **[memory]**; opto cell models in the DAFx literature **[memory]**.
6. **Germanium Fuzz Face and its input-impedance interaction with the guitar** (the fuzz sounds different through a buffer). Holmes, *Guitar effects-pedal emulation and identification*, PhD, Queen's University Belfast (DAFx19 thesis) **[checked]**; Yeh's thesis on circuit simulation **[memory]**.
7. **Klon-style clean-blend overdrive, treble booster (Rangemaster), Tone Bender.** Circuits, not new maths; the building blocks (diode clipper, shelf, transistor curves) exist.
8. **Ladder / state-variable filter pedal.** The SVF (Zavalishin) is in the envelope filter; a Moog ladder (Huovilainen, DAFx-04 and 2006 **[memory]**; Stilson & Smith 1996 **[memory]**) is not offered as a pedal.
9. **Frequency shifter** (Bode; our Hilbert pair is the building block). Not in the engine as a pedal.
10. **Output transformer and speaker breakup** (power-amp saturation with hysteresis; a loudspeaker that distorts at high excursion). Jiles-Atherton transformer / tape hysteresis in real time: Chowdhury, DAFx-19, *Real-time physical modelling for analog tape machines* **[memory]**.
11. **Pickup model** (single coil / humbucker as a resonant filter in front of the amp, so a guitar with the wrong pickup sounds right). Open question; not found in this search.
12. **Neural capture loader** (load a model of a real amp or pedal made with the Neural Amp Modeler or similar). Wright, Damskagg, Juvela & Valimaki, *Real-time guitar amplifier emulation with deep learning*, Applied Sciences 2020 **[memory]**; Comunita, Steinmetz & Reiss, *Differentiable black-box and gray-box modeling of nonlinear audio effects*, Frontiers in Signal Processing 2025 **[checked]**. A licensing and real-time cost decision, not a few lines.

## 4. Papers: where to look

**Surveys and method.**
* Pakarinen & Yeh, *A review of digital techniques for modeling vacuum-tube guitar amplifiers*, Computer Music Journal 33(2), 2009 **[checked]**.
* Wave digital filters for virtual-analog pedals **[checked as a topic]**; the AIDA-DSP *analog modelling techniques review* (2020) is a readable overview **[checked]**.
* Yeh, Abel & Smith, DAFx-07, diode limiter by ODE: already in `LEPP_AMP_DSP_REFERENCES.md`.

**Pedals.**
* Eichas, Moeller, Zoelzer, DAFx-14: *Physical modeling of the MXR Phase 90 guitar effect pedal*, with an efficient JFET model **[checked]**. Our phaser is a generic all-pass cascade; the Phase 90's four stages and its JFET gain law are what makes it that pedal.
* Bernardo, DAFx-25: hybrid analog-digital effects through programmable impedance **[checked: title and topic only]**.
* Raffel & Smith, DAFx-10 (BBD) **[checked]**.

**Experimental (what the math pedals in LEPP already follow, and where to go next).**
* Esqueda, Poentynen, Parker & Bilbao 2017, wavefolders (Lockhart, Serge): FOLD **[in the references]**.
* Chebyshev waveshaping, Lorenz LFO, Karplus-Strong, granular, spectral freeze: all in the engine.
* Next: neural capture (3.12), differentiable pedal models (Comunita et al. 2025 **[checked]**), a spring tank (3.1), hysteresis (3.10).

## 5. How efficient is each part? (48 kHz, one core, the pedal's own cost)

Reading guide: an effect with no oversampling and no nonlinearity costs 0.01 to 0.06 %. Anything over 0.2 % is doing real work or is a candidate to optimise.

| Pedal | CPU | What it costs | Verdict |
|---|---|---|---|
| gate, boost, volume, crush, ring, glitch | 0.01 to 0.02 % | nothing | ok |
| comp, wah, tremolo, string, lor | 0.02 to 0.04 % | one envelope or filter | ok |
| delay, tape, shim, rotary, reverb | 0.03 to 0.15 % | delay lines and filters | ok |
| MOD phaser / flanger / vibrato | 0.07 % | per-sample LFO (one `sin`), delay read | ok |
| **MOD chorus 4 voices** | **0.30 -> 0.16 %** (this work) | was 16 `sin`/`cos` calls per sample: now 2 and angle addition | fixed (1.9x) |
| **CHORUS 3 voices (new)** | 0.15 % | one phasor per voice, cubic interpolation, 6 taps | ok (per voice cheaper than MOD and better quality) |
| DIST (new) | 0.21 % | 4x oversampling and a table ADAA | ok |
| OD tube screamer | 0.31 % | 4x oversampling, ADAA tanh | ok |
| fold | 0.27 % | `std::cos`/`std::sin` in double, per stage per oversampled sample | **candidate**: table or polynomial |
| tuner | 0.19 % | YIN on a thinned stream | ok (it is a measurement) |
| whammy, harm, drop, spc | 0.16 to 0.36 % | phase vocoder / FFT | ok (FFT-bound) |
| fuzz | 0.70 % (was 0.8) | 4x oversampling, two ADAA stages | **candidate**: the biggest single pedal |
| sinh | 0.51 % | series and Hilbert at 2x | **candidate** |
| amp (3 stages, 8x) | 1.76 % (was 2.0) | 8x oversampling, three ADAA stages, tone stack at the high rate | the biggest cost; see below |
| IR cabinet 100 ms | 0.15 % | 128-tap direct head, partitioned FFT tail | already efficient; four accumulators and measured FFT plans gained nothing |

**What was done to the shared parts this round** (outputs checked against the old code, see `pedal_audit perf`):

* ADAA tanh: 2.4x faster, **bit-identical** (one vector division for four samples, previous-sample shift by a lane permute).
* Half-band IIR oversampler: 27 % faster, within -132 dB of the old one (path A and path B as two SSE lanes, transposed all-pass form: one fused multiply-add from input to output instead of two operations).
* The amp's core now uses the batch version of ADAA (bit-identical, 3 % less).
* MOD chorus LFO: 1.9x faster (0.30 to 0.16 %), within -86 dB.

**Why the amp is still 1.8 %.** The preamp's three ADAA stages are now cheap. What is left is a chain of dependent filters (the interstage high-passes, the tone stack, the power stage) running at 8x the sample rate: each filter needs the previous sample's state, so the work cannot be spread across SIMD lanes (that is why structure-of-arrays does not help here: there is no second independent signal to put in the other lanes). The honest ways to cut it are (a) a lower oversampling factor where the aliasing test allows it (it did not for the fuzz: -36 dB against the -40 dB we hold), (b) moving the linear tone stack out of the oversampled region (it changes the signal path, so it needs a listening test, not a bit-exact proof), (c) skipping the stage entirely while the gate is closed.

## 6. Array of structures or structure of arrays?

* **Array of structures** (L R L R interleaved): right at the card and the host edges, and almost every pedal here is mono anyway.
* **Structure of arrays**: only where there are many independent lanes of the same arithmetic: FFT bins (the spectral pedals), grains, filter banks, convolution partitions, chord voices. In this engine those are already written in split form (the cabinet's partition spectra are split real / imaginary).
* For a chain of recurrent filters on one signal neither layout vectorises across time. The gains available there are latency, not width: transposed forms, two independent paths per register (done in the half-band), and fewer filters.

## 7. Batch 1 built (2026-11-17), and the review of each against its paper

| Pedal | Built from | Measured | Compared with the literature | Next step |
|---|---|---|---|---|
| FREQ SHIFT | Bode 1965 / Wardle DAFx-98 structure; Niemitalo all-pass pair; complex analytic signal times a rotating phasor | shifted tone 0.00 dB, image -50.5 dB at 48 kHz (-45.1 at 96 kHz), spiral -6.01 dB per pass | The image is limited by the all-pass splitter's 1-degree band (25 Hz to 8 kHz). A longer chain or an optimised IIR design would deepen it; a Weaver-method shifter avoids the wideband splitter but limits the range | optional: longer chain at 192 kHz |
| T-ZERO FLANGE | Dattorro 1997 delay-line modulation; through-zero by delaying both paths | delay trajectory exact to 0.07 samples incl. negative values; combs null below -120 dB | Same structure as Dattorro's flanger; the through-zero arrangement follows the Sound On Sound description (no digital recipe was found in the sources checked). Costs D = DEPTH + abs(MANUAL) + 0.5 ms of dry latency | none |
| LADDER | The circuit equations (per-stage tanh), trapezoidal rule, delay-free feedback solved by Newton (one step from an extrapolated start, vector tanh) | within 0.07 dB of the analytic linear response; Newton 1 step vs 6: -91.8 dB; sings at 988 Hz for a 1000 Hz cutoff (saturation pulls the pitch, as on the real ladder); CPU 0.47 % | This is the structure of D'Angelo & Valimaki (2013/2014) (their equations were not read; the maths here is derived from the circuit ODE) with a tanh on every stage as Huovilainen has. An earlier version with one saturating stage was replaced. | a SPICE reference run would settle the exact nonlinear match |

### Remaining list, in the order I would do it

1. **Pickup model** (low: a complex pole pair; the RLC values from measured pickups need a source better than the forum posts found here; Horton & Moore AJP 2009 is the teaching model).
2. **BBD analog delay** (Raffel & Smith DAFx-10; read the paper's equations, not just its abstract).
3. **Klon-style transparent overdrive** (circuit from the ElectroSmash analysis; reuses the DIST gain stage and diode clipper).
4. **Opto compressor** (DAFx-23 paper 50, a physical vactrol model, and Eichas HSU Hamburg; read them first).
5. **Fuzz Face / Rangemaster / Tone Bender** (Holmes, Holters & van Walstijn DAFx-17; needs a transistor solver).
6. **Looper**: waits for your choice of maximum loop length (20 s mono at 192 kHz is 15 MB).
7. **Spring reverb**: waits for a freedom-to-operate check: **US 8,391,504 B1 (Abel, Berners: artificial reverberation employing dispersive delays)** appears in the search results; its status and claims are not checked.
8. **Output transformer / speaker breakup**: needs validation data (a real amp measurement) before it is claimed to be accurate.

### Commercial flags found while checking

* Pedal names: do not use *Moog, Klon, Fuzz Face, Phase 90, LA-2A, Rangemaster, Tone Bender* as product or knob names (trademarks): the pedals here are called LADDER, DIST, OPTO and so on.
* Polyphonic pitch shifting (DROP, HARMONY): freedom to operate unchecked (noted earlier).
* FFTW is GPL: the cabinet and the spectral pedals link it (noted earlier).
