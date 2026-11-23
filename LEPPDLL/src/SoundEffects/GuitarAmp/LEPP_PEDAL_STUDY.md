# LEPP-Amp pedal study: does each pedal match its paper, and is it the best implementation?

2026-11-17. Method: read the code of the pedal, compare it with the paper (or circuit) it claims, measure it, and say what is different. Verdicts:

* **OK**: the maths is the paper's, and an audit test shows it.
* **~**: an approximation of the paper (what is simplified is stated).
* **X**: it does not match what it is named after.
* **FIXED**: a deviation found in this study and corrected, with the test.

What was re-read line by line for this study (2026-11-17): compressor, wah, overdrive (all three types), fuzz, octave, the whole MOD pedal, delay, reverb, and in `AmpPedals.h` the pitch shifter (whammy, harmony), envelope filter, Uni-Vibe, rotary, ring modulator, bit crusher, tape echo, shimmer, talk box, Doppler, Hilbert pair. The new pedals (DIST, CHORUS, FREQ SHIFT, T-ZERO FLANGE, LADDER) were written this month with a maths test each. The math pedals of `AmpPedals2.h` (fold, harmonic, f(x), Z-plane, Lorenz, glitch, grain, spectra, string, corrupt, harm-trem, swell, reverse delay, drop) and the amp's blocks were checked in the 2026-11-16 audit (`LEPP_AMP_AUDIT_2026-11-16.md`) and are listed here from it; they were **not** re-read today.

## Fixed in this study

| Finding | Why it was wrong | What was done | Test |
|---|---|---|---|
| **The Tube Screamer was a bare tanh** | The pedal's character is its circuit: a 720 Hz high-pass in the op-amp's ground leg (the mid-hump) and diodes in the FEEDBACK loop, so they limit the voltage added to your signal. A tanh has neither. | `TsCore`: Yeh, Abel & Smith's feedback-loop model, trapezoidal rule, implicit step solved by a tabulated inverse (Hermite, rebuilt in 0.2 ms when a knob moves); own 4x oversampler; level matched at 1 kHz | gain = 1 + Zf/Zg (diodes' conductance included) to 0.03 dB at 3 settings; table vs Newton to convergence -118 dB; diodes hold 0.46 V; ASYM; aliasing -53 dB. CPU 0.52 % (was 0.31 %) |
| **Every time-varying delay read with LINEAR interpolation** | Linear interpolation is a 2-tap low-pass: it loses 0.45 dB at 5 kHz and the pitch shifters' read heads image (Laakso et al. 1996; Dattorro 1997) | `readRing` (whammy, harmony, shimmer, rotary, tape, Doppler, glitch) and `readFrac` (chorus, flanger, vibrato, delay) now use 3rd-order Lagrange; linear only where the delay is under 3 (2) samples | read error at 5 kHz: -48 dB against -26 dB for linear; all 330 checks, stress, torture pass. CPU: chorus/flanger 0.08 -> 0.13 %, delay 0.03 -> 0.06 % (the price of the 4-tap read) |
| **The ladder had a single saturating stage** | The real ladder saturates in every stage; one tanh at the input has a different drive character | `Ladder`: the circuit ODE per stage, trapezoidal, the delay-free feedback solved by Newton, vector tanh | linear response to 0.07 dB; 1 Newton step vs 6: -91.8 dB; rings at the cutoff; CPU 0.47 % |
| **Three smaller law errors** | Compressor: the linked detector averaged |L| and |R| (a peak detector takes the larger). Phaser: the all-pass coefficient swept linearly (0.30 to 0.90), so the notch moved unevenly in pitch. Envelope filter: the cutoff swept linearly in Hz | detector takes the max; both sweeps are exponential in frequency between the SAME end points as before (phaser 6.9 kHz to 0.74 kHz; envelope filter LOW to LOW + RANGE x 450 Hz) | phaser notch counts (N/2 for N stages at 48 and 96 kHz); all other checks unchanged |
| **ADAA tanh and the half-band IIR** (earlier this session) | Slow scalar divisions and a long dependency chain | One vector division; two SSE lanes | bit-identical / -132 dB; see `LEPP_PEDAL_SURVEY.md` |

## Pedal by pedal

| Pedal | Paper / circuit | Verdict | What is simplified or wrong | Next |
|---|---|---|---|---|
| Compressor | Giannoulis, Massberg & Reiss, JAES 2012 | OK (detector FIXED) | the gain computer and soft knee are the paper's; the stereo link now takes the larger side | none |
| Noise gate | state machine with hysteresis and hold | OK | GATE HOLD is now a knob | none |
| Wah | Holters & Zoelzer, DAFx-11 (nodal DK model of the Cry Baby) | **FIXED (2026-11-18)** | now the paper's circuit: netlist and Table 1 values, companion models, the pot as a rank-2 Woodbury update, transistors linearised at their exact bias (no iteration). Measured against the circuit's own solution: 0.1 dB, 0.5 %. NOT modelled: the paper's large-signal transistor saturation (its Newton solve) | the large-signal behaviour, non-iteratively, if a closed form is wanted |
| Overdrive: Screamer | Yeh, Abel & Smith DAFx-07 | **FIXED** | none left of substance | |
| Overdrive: Treble | Holmes et al., DAFx-17, Fig. 8 (OC44 Rangemaster) | **DONE (2026-11-18)** | circuit on the same solver (full Ebers-Moll, it saturates), 2 ports; at 1 V / 1.2 kHz the output swings -2.5 to 5.5 V as the paper's Fig. 10; 26 dB more gain at 3 kHz than at 100 Hz; 2.1 % CPU | - |
| Overdrive: Blues | Marshall Blues Breaker schematic | ~ | a biased tanh with ADAA, not the circuit | NOT DONE: no schematic with values could be sourced (no readable paper); the engine can take it as soon as one is |
| Overdrive: Distort | the RAT / DS-1 diode clipper (Yeh DAFx-07) | ~ | a hard clip with ADAA (the DIST pedal is the circuit version) | route Distort to DIST's clipper |
| Fuzz: Muff | Kuusela, re-engineering the Big Muff (4 x BC549C, diodes in the feedback of stages 2 and 3, passive tone stack) | **DONE (2026-11-18)** | the schematic on the nodal DK solver (AmpCircuit.h): 7 nonlinear ports, 2 to 3 Newton steps per sample, 2x oversampled, 4.8 % CPU at 48 kHz. Verified: against converged Newton (2e-8 V), reduced 7-port form against the full 12-port circuit (4e-8 V to a 1 V input), tone stack 13 dB each way. STATED: the paper gives no transistor model, the BC549C is frozen to a small-signal SPICE class (Is 7.6 fA, BF 486, BR 2.5); the 100 k sustain and tone pots and the source impedance (ideal) are my choices | a lighter Newton (block-tridiagonal) |
| Fuzz: Face | Holmes, Holters & van Walstijn, DAFx-17, Fig. 9 (AC128, germanium Ebers-Moll) | **DONE (2026-11-18)** | the paper's netlist as read from its figure, same solver, 4 ports, 2.7 % CPU. Output for 10 mV / 100 mV in (all pots max) is 0.030 / 0.105 V peak, inside the paper's Fig. 11 range. STATED: the paper's collector network (R1 11 k then R2 680 k to ground) puts Q2 at the edge of saturation, as the paper says it biases the transistor differently from the Rangemaster; the knob sense (maximum = wiper at the supply end) follows the paper's `all pots at maximum` | confirm the netlist against a second source |
| Fuzz: Classic | (kept) | - | two tanh stages and a tilt | - |
| Octave | analog octavers: flip-flop divider (down), full-wave rectifier (up) | OK in principle | tracked by a zero-crossing flip-flop with hysteresis; as monophonic as the originals | none |
| Tremolo | Reiss & McPherson 2014 | OK | one amplitude law; bias, opto and harmonic tremolo are different circuits (harmonic is its own pedal) | none |
| Phaser | Smith, PASP (all-pass cascade); Eichas et al. DAFx-14 (Phase 90) | ~ (sweep FIXED) | the all-pass cascade is right and the sweep is now exponential in frequency; the end points (6.9 kHz, 0.74 kHz) are still the old 44.1 kHz design constants, and there is no JFET gain law | end-point knobs; Phase 90 model |
| Chorus / flanger / vibrato (MOD) | Dattorro 1997; Laakso 1996 | ~ -> better | cubic read now; the base delays (20 ms and 5 ms) are fixed; no BBD | the CHORUS pedal covers the rest |
| Delay | digital delay with tone in the feedback | OK | the multi-tap weights (0.6 per tap) are a design choice; cubic read now | none |
| Reverb: Hall, Room | Jot & Chaigne 1991 (FDN) | **FIXED (2026-11-18)** | 8 mutually prime lines, Householder matrix, first-order loop filters with the exact closed-form solution for T60 at DC and at Nyquist, tone correction; measured T60 within 4 % at 250 Hz and within 12 % at the high bands | none |
| Reverb: Spring | dispersive all-pass chains (Abel et al. 2006; Valimaki, Parker & Abel 2010; Parker 2011) | ~ (still Freeverb) | not a spring; a true spring waits for the patent check (US 8,391,504 B1) | after the patent check |
| Reverb: plate | Dattorro 1997 | OK | the figure-of-eight tank, the paper's delays, taps and coefficients | none |
| Whammy / Harmony | two-head delay-line pitch shifter (a window of whole periods, from the tuner) | ~ | a classic technique; monophonic by construction; cubic read now | none |
| Envelope filter | Zavalishin ZDF state-variable filter | OK (law FIXED) | the cutoff now sweeps exponentially; the constants 450, 0.6, 1.4 and 0.4 (range scale, detector gain, output mix) are unexplained design choices | derive them or expose them |
| Uni-Vibe | no complete paper found | ~ | four first-order all-pass stages (right) with spreads (1, 0.82, 0.66, 0.5) and a lamp law (pow of a sine) that are not the circuit's photocell dynamics | measured data needed |
| Rotary | Smith, Serafin, Abel & Berners, ICMC 2002 (Doppler of the Leslie) | OK | the 800 Hz crossover, horn Doppler and amplitude are there; no cabinet reflections | none |
| Ring modulator | ideal multiplier; Parker DAFx-11 (diode ring) | ~ | an ideal multiplier by design | none (FREQ SHIFT is the complex version) |
| Bit crusher | definition | OK | | |
| Tape echo | Chowdhury DAFx-19 (Jiles-Atherton hysteresis, bias, loss filter) | **FIXED (2026-11-18)** | the paper's record head, bias, J-A magnetisation with explicit RK4 (no iteration), play-head loss FIR. Differences, all stated: the paper's field scaling is inconsistent as printed (1.0 FS is set to the tape's coercivity, 27 kA/m); the bias is 1/7 of the internal rate (54.9 kHz) so it cannot alias to a tone; 8x oversampling not 16x; a 10 Hz DC block; wow and flutter are sines (the measured TC-260 timing is not published). 3.8 % CPU | a cheaper integrator of the same equation |
| Shimmer | none for these numbers | ~ | a 4-line Hadamard network with a pitch-shifted feedback; stability guarded | none |
| Acoustic simulator | Karjalainen & Smith 1996 (body modelling) | ~ | equalisation plus two reflections, not measured body filters | none |
| Talk box | Peterson & Barney 1952 (formants) | OK in principle | three SVF formant bands over five vowels | none |
| Doppler | exact retarded-time solution for a moving source | OK | exceeds the textbook shortcut (the quadratic is solved) | none |
| Tuner | de Cheveigne & Kawahara 2002 (YIN) | OK | measured: 288 cases, never a wrong note | none |
| Hilbert pair | Niemitalo's all-pass chains | OK | measured 0.7 degree over 60 Hz to 8 kHz | none |
| New: DIST, CHORUS, FREQ SHIFT, T-ZERO FLANGE, LADDER | papers listed in the survey | OK | each checked against its own maths (see the survey) | |
| sinh(z), fold, harmonic, f(x), Z-plane, Lorenz, glitch, grain, spectra, string, corrupt, harm-trem, swell, reverse delay, drop | each cites its source in the code | OK (2026-11-16 audit) | not re-read today | |
| Amp: preamp, tone stack, power amp, cabinet | Koren 2003 (triode), Yeh & Smith 2006 (FMV stack), Dattorro, Pakarinen & Yeh 2009 | OK / ~ (2026-11-16 audit) | the preamp is cascaded tanh ADAA stages by default (the triode stage is optional); the power stage is a clip plus sag; the cabinet is a filter model with an IR loader | not re-read today |

## Priority list from this study

1. Reverb: replace Freeverb with an FDN (Jot & Chaigne): the most audible weakness.
2. Wah: the real circuit (needs the paper's component values).
3. Phase 90 model; the phaser and envelope-filter end points as knobs.
4. Tape: Jiles-Atherton hysteresis.
5. Big Muff circuit: DONE. Blues Breaker and Distort (RAT / DS-1) circuits: NOT DONE, no source with a schematic and values was readable; both need only a netlist now (AmpCircuit.h has resistors, capacitors, Ebers-Moll transistors, diodes, diode pairs; op-amp stages need a small addition).
6. Fuzz Face / Rangemaster: DONE (germanium Ebers-Moll from the DAFx-17 paper). Tone Bender: NOT DONE, no netlist or values found.
7. The circuit engine (AmpCircuit.h): nodal DK, one matrix of the size of the number of nonlinear ports, SPICE junction limiting, at most 16 Newton steps per sample (2 to 3 on average), operating point by source-stepped Newton at start-up. Every pedal is tested against the same solve run to convergence.

## Added 2026-11-19 (the missing fundamentals)

| Pedal | Source | Status | Notes |
|---|---|---|---|
| Auto-pan | equal-power pan law | done | constant power at every angle; DEPTH 0 leaves stereo untouched |
| Looper | - | done | 12 s mono, Rec/Play/Dub, 3 ms seam fades; repeats bit-exact |
| BBD delay | Raffel & Smith, DAFx-10 | structure done, constants mine | delay N/(2 f_clk) verified (sample 4815 vs 4800 + filters 13); filters 4th-order at 0.3 f_clk (mine); companding and the sample-and-hold staircase not modelled |
| Opto compressor | Giannoulis et al. 2012 (static) + the LA-2A's published timings | done, constants mine | two-state cell; release 80 ms after a 50 ms burst, 3.5 s after a 5 s one |
| Phase | Eichas et al., DAFx-14 (structure) | structure done, constants mine | four all-pass stages, JFET-resistor sweep law; notch at 0.414 f_c verified; the real JFETs' measured curves and their signal-dependent distortion are not modelled |
| Spring reverb | Abel et al. 2006; Valimaki, Parker & Abel 2010 | structure done, constants mine | 2 springs x 96 first-order all-pass stages in a feedback loop; chirp 6.8 ms; RT60 within 5 % of the knob at 1, 2 and 4 s. Plain long chain only; Parker's efficient dispersion structures are patented (US 8,391,504 B1): get that checked before selling. Replaces the Freeverb-based Spring |
| Room | Allen & Berkley 1979; Sabine | done | see the audit |
| Chorus SPACE | - | done | copies placed round the listener in the complex plane |
