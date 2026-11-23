# Lepp-Amp: the fourteen new pedals (and the three fixes before them)

Source: `AmpPedals2.h`. Every pedal here is checked against its own maths by `pedal_audit math` (221 checks pass). A pedal's footswitch is its first control; the order of the 40 pedals can be changed by dragging, and is saved in presets.

## Fixes done first
| What | Before | Now |
|---|---|---|
| Hilbert pair (the phase splitter behind sinh(z), Z-PLANE) | 41 Hz at 192 kHz was 18 degrees off | the coefficients are designed for the sample rate (4 sections to 150 kHz, 5 sections above): 0.2 degrees at 41 Hz, 96 / 176.4 / 192 kHz |
| OCTAVE -2 | none | a second flip-flop that changes side on every second change of the first: 220 Hz -> 55.00 Hz, 146.83 -> 36.70 Hz |
| ASYM on OVERDRIVE and FUZZ | none | a bias before the curve: the 2nd harmonic goes from -240 dB to -18 dB (screamer), -7 dB (hard clip), -23 dB (fuzz); the DC it leaves is taken out |

## Math pedals
| Pedal | Sound | Maths | Knobs | Checked |
|---|---|---|---|---|
| **FOLD** | glassy, bell-like overtones that move as you pick harder | a signal over the threshold is folded back, not clipped. Sine fold: y = sin(pi/2 a x), so for a note it is 2 sum (-1)^k J_(2k+1)(z) cos((2k+1)t): odd harmonics sized by Bessel functions. Triangle fold: (2/pi) asin(sin u). First-order ADAA on every stage, oversampled | FOLD (drive), SYMM (bias: even harmonics), STAGES 1-4, SHAPE sine/triangle, MIX, LEVEL | h3/h1, h5/h1 equal the Bessel ratio (-8.9, -31.0 dB) and the triangle's numerical Fourier series (+2.0, -11.9 dB) |
| **HARMONIC** | a harmonic EQ: a touch of 2nd for warmth, 3rd for hollow, 5th for nasal | Chebyshev: T_n(cos t) = cos(n t), so a full-scale sine through the polynomial gets exactly the harmonics asked for. The input is divided by its own size first (12 Hz RMS) so it is exact at any playing level | H2, H3, H4, H5, LEVEL | h2..h5 = 0.30, 0.20, 0.10, 0.05 to 0.05 dB, at amplitude 0.4 and 0.03 |
| **f(x)** | whatever the formula makes | five formulas of u = DRIVE x: e^u, cos(cos u + A u^2), u e^(-u^2), tanh(u) cos(B u), atan(u). ADAA through a table of the formula's antiderivative (4096 points, rebuilt when a knob moves) | FORMULA, A, B, DRIVE, MIX | harmonics 2 and 3 of each formula equal the numerical Fourier series of that formula within 0.02 dB |
| **Z-PLANE** | a clean octave up with no fuzz (z^2), in-between pitches (z^1.5), sub-octave (z^0.5); hollow vocal tone (sin z); a buzz without clipping (Moebius) | the guitar as a turning number z = re + i im, mapped through a function of a complex variable, real part out. z^p: |z|^p e^(i p theta), the angle followed sample to sample and unwrapped, so no click at the branch cut. sin z = z - z^3/3! + ...; Moebius 1/(1 - r z) - 1 = sum r^n z^n | MAP, P, R, A (the size of z), MIX | z^0.5, 1.5, 2, 3 give 110, 330, 440, 660 Hz for 220 Hz to 0.00 cents; sin z harmonics A^n/n! to 0.02 dB; Moebius h_n = r^n to 0.02 dB; a chord obeys the binomial series C(p,k) r^k to 0.15 dB |

Note on Z-PLANE chords: two notes of exactly equal size make z pass through zero, where the angle is undefined. That is the maths, not a bug; with one note louder it is the binomial series above.

The paper behind FOLD (Esqueda, Poentynen, Parker, Bilbao 2017) models the Lockhart and Serge circuits with the Lambert W function. I could not download it (403 / too large for the fetch tool), so FOLD implements the folding curves themselves, whose harmonics are exact and tested, not the circuit constants of that paper. Send me the PDF text and I will add the circuit models as extra SHAPES.

## Chaos and texture
| Pedal | Sound | Maths | Knobs | Checked |
|---|---|---|---|---|
| **LORENZ** | a modulation that never repeats | the Lorenz system x' = 10(y - x), y' = x(rho - z) - y, z' = xy - (8/3)z integrated live with 4th-order Runge-Kutta at 1 kHz; x scaled to -1..1 moves a filter, the pitch, the volume or the pan | TARGET, SPEED, CHAOS (rho 14 calm .. 50 nervous), DEPTH | 2 s of chaos match a 16x finer integration to 1e-3 (x = -9.09824 both); bounded in -1..1 over 60 s; CHAOS 0 settles; pan keeps the power constant |
| **GLITCH** | stutter, backwards fragments, tape machine dying | a ring buffer cut into slices of SIZE ms; with probability CHANCE a slice becomes: Stutter (the last quarter-slice looped), Reverse (the slice backwards), Tape-stop (read speed 1 -> 0). 3 ms splices | MODE, SIZE, CHANCE, MIX | reverse equals the input mirrored to 1e-6; stutter loops it exactly; tape-stop is 750 Hz at 25 % and 500 Hz at 50 % of a 1 kHz slice |
| **GRAIN** | clouds, frozen chords that hang and sparkle | the last 1.5 s cut into Hann grains of SIZE ms, random place, pitch (up to +-12 semitones) and pan; DENS grains a second (max 48 at once); loudness divided by sqrt(grains at once) | SIZE, DENS, SPREAD, FREEZE live/freeze, MIX | frozen with nothing coming in, the cloud keeps the note (centre 440 Hz) |
| **SPECTRA** | an endless, still pad from one moment; or the sound smeared to glass | short-time Fourier transform (40 ms frames, quarter-frame hop, own small FFT, real-signal trick). FREEZE holds each bin's magnitude and keeps turning it at its own measured frequency (phase vocoder, Dolson 1986, Laroche & Dolson 1999); SMEAR averages magnitudes over time; BLUR randomises phases | FREEZE, SMEAR, BLUR, MIX | the sound rebuilds to 2e-7; a frozen two-note chord holds both notes within 0.03 Hz and 0.2 dB for 2.5 s |
| **STRING** | the guitar excites a sitar string, a metal bar, a bell | String: Karplus-Strong (1983), delay fs/f0 with a loss filter, tuned by a first-order all-pass (Jaffe & Smith 1983), loop gain 10^(-3L/(T60 fs)). Bar / Bell: six 2-pole resonators at the free-bar partials 1, 2.756, 5.404, 8.933, 13.34, 18.64 (Rossing) or the church-bell partials 0.5, 1, 1.183, 1.506, 2, 2.514 | MODE, PITCH (MIDI note), DECAY (T60), MATRL, MIX | in tune to 1.3 cents at 4 pitches x 2 materials; T60 -33.6 dB where -30 is asked; bar and bell partials within 0.2 cents; stable at 18 extreme settings |
| **CORRUPT** | digital failure | the sound as 16-bit integers (first rounded to BITS), with random single-bit flips (XOR 1 << b); flips per second = 4000 CHANCE^2; WHICH picks the bit | BITS, CHANCE, WHICH, MIX | 16 bits, no flips: the guitar to half a step; 8 bits: 256 levels on the grid; 9944 flips in 10 s where 10000 are expected; WHICH 0 flips 1 LSB, WHICH 1 flips 0.5 to 1.0 |

## Classic
| Pedal | Sound | Maths | Knobs | Checked |
|---|---|---|---|---|
| **HARM-TREM** | the brownface throb: lows and highs pulse in opposite phase | 4th-order Linkwitz-Riley crossover; gain_low = 1 - D/2 (1 + s), gain_high = 1 - D/2 (1 - s), s the LFO (SHAPE squares it) | RATE, DEPTH, XOVER, SHAPE | depth 0 is flat to 0.000 dB from 50 Hz to 12 kHz; the bands' envelopes anti-correlate |
| **SWELL** | removes the pick attack; every note fades in | onset = a 2 ms envelope jumps above a 40 ms one; the sound is delayed 5 ms (the only latency) so the gain is zero when the attack arrives; then a rise over RISE ms, linear to squared (the ear's curve) | SENS, RISE, CURVE | first 3 ms are silent; the peak comes at 301 ms on a 400 ms swell; vibrato does not trigger it; every pick is found |
| **REVERSE** | every phrase comes back backwards | two reading heads run backwards through the last TIME ms, half a slice apart, each under a Hann window (the windows add to exactly 1) | TIME, RPT, MIX | the wet sound equals the model to 2e-7; a constant gives exactly 0.3 + 0.3 |
| **DROP** | the whole chord tuned down or up | phase-locked vocoder pitch shift (Laroche & Dolson 1999): spectrum split into regions around peaks, each moved as a unit and turned at ratio x its measured frequency; TIGHT resets the phases on an attack. Latency one frame (42.7 ms) | SEMI (-12..+12), MIX, TIGHT | -12, -5, -2, +7, +12 semitones land within 0.0 cents; a chord is moved with each note exact, level -0.6 dB. **Patent note: polyphonic pitch shifting is a patented field; check before selling.** |

## Cost (48 kHz, one core, the pedal's own cost) and memory
FOLD 0.38 %, HARMONIC 0.14 %, f(x) 0.19 %, Z-PLANE 0.20 %, LORENZ 0.05 %, GLITCH 0.02 %, GRAIN 0.15 %, SPECTRA 0.36 %, STRING 0.03 %, CORRUPT 0.05 %, HARM-TREM 0.06 %, SWELL 0.04 %, REVERSE 0.07 %, DROP 0.34 %. At 192 kHz SPECTRA and DROP cost about 1.5 % each (their frames are 8192 long).
Memory of one whole amp with all 40 pedals built: 3.4 MB at 48 kHz (2.5 MB before the new pedals), 6.6 MB at 96 kHz, 13 MB at 192 kHz.

## DIST (metal distortion) and the chug

`pedals::Dist` in `AmpPedals2.h`, slot `SDist` (after the boost, before the fuzz), knobs `dist_*`.
It is a circuit, not a fitted curve:

1. Gain stage, the Tube Screamer op-amp network: `H(s) = 1 + Zf/Zg`, `Zf = Rf/(1 + s Rf Cf)` (`Rf` = 51 k + 500 k audio-taper GAIN pot, `Cf` = 51 pF),
   `Zg = Rg + 1/(s Cg)` (`Rg` = 4.7 k). `Cg` is set from TIGHT: corner `1/(2 pi Rg Cg)`, 60..1500 Hz, 720 Hz = the Tube Screamer. Bilinear transform of the
   polynomial in s (N = 1 + s(tf+tg+tx) + s^2 tf tg, D = 1 + s(tf+tg) + s^2 tf tg). Checked against the analogue H(s): within 0.02 dB.
2. Clipper: anti-parallel diodes behind 1 k, `vin = vo + R 2 Is sinh(vo/(n Vt))`, solved into a 8192-point table at start-up (shared between instances), first-order ADAA on
   the table's antiderivative, 4x oversampled. Silicon 1N4148 (Is 2.52 nA, n 1.752, saturates at +-0.694 V) or germanium (Is 200 nA, n 1.3, +-0.369 V).
3. MID: one RBJ peaking band, -12..+12 dB at 300..2000 Hz. 4. HI CUT: a 2-pole low-pass, 2..12 kHz. LEVEL: the clipped signal is normalised to the saturation voltage first.

Measured (pedal_audit math / ampdiag [6] / cpu): equations exact; non-harmonic energy -47.5 / -53.2 / -56.9 dB under the harmonics at 44.1 / 48 / 96 kHz; CPU 0.33 % at 48 kHz.
Chug rig (palm-muted low E, hi-gain amp, 4 stages): TIGHT 720 moves the 82 Hz share of the output energy from -1.1 dB to -8.2 dB and the 1-4 kHz share from -22.6 to -2.4 dB.

New amp knob `gate_hold` (0..200 ms, default 40: the old fixed value). A chug wants 5-10 ms hold and 20-40 ms release.
