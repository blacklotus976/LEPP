# Lepp-Amp pedal audit, 2026-11-16: every pedal against its own maths, and its CPU

Tool: `tests/pedal_audit.cpp` (`pedal_audit math`, `pedal_audit cpu`, `pedal_audit ampsplit`). 99 checks pass, 1 is a known open limit (below).
Each check is a property a textbook gives exactly (a filter's -3 dB point, the harmonic series of sinh, a compressor's transfer law, an echo's delay), measured on the real pedal at 44.1 / 48 / 96 / 192 kHz.

## 1. What the measurements found, and what was done

| Finding (measured) | Fix |
|---|---|
| **Shimmer ran away**: peak 9e12 after a few seconds at DECAY = AMOUNT = 1 (the pitch shifter does not move DC / sub-bass, so it came back with gain > 1) | 2nd-order 90 Hz high-pass in the shifted feedback + a soft ceiling on the loop input. Now bounded at every setting; the test runs 60 s at the worst case |
| **Reverb DECAY knob was not seconds**: 1 s -> 1.43 s, 4 s -> 2.5 s | Every comb gets g = 10^(-3 L / (RT60 fs)) (Schroeder 1962): the knob is now the low-frequency RT60 in seconds, measured within 25 % at 1, 2, 4 s at every rate |
| **Doppler used the shortcut pitch 1 + v/c**: 24 cents flat at 40 m/s | The exact retarded time: (c² - v²) τ² - 2 A v τ - (N² + A²) = 0, solved in closed form. Loudness, air and side now belong to where the source *was* |
| **Boost / Volume glide was 0.002 per sample**: 11 ms at 44.1 kHz, 2.6 ms at 192 kHz; and a pedal woke at gain 1 | Glide is 11.3 ms at every rate; the pedal wakes at its level |
| **Crush**: 17 levels at "4 bits"; a counter that overflows after ~12 h | An exact N-bit grid (-1 .. 1 - 2^(1-N)), a down-counter |
| **Overdrive and fuzz aliased**: non-harmonic energy -28 dB (TS), -27 dB (fuzz) at 44.1 kHz | OD: ADAA + 2x oversampling (-48 dB). Fuzz: both tanh stages ADAA'd, 4x (-40 dB). Octave / sinh / OD pick their oversampling by rate (4x, 2x from 88.2 kHz, none from 176.4 kHz) |
| Presets stored the amp model / tone model / power class / cabinet type but **loading ignored them** | They are applied now (names this build knows only) |
| Tuner / whammy / harmony: the fundamental refine ran 41 sequential 2048-step recurrences | Eight frequencies per AVX2 pass, YIN lag sums in AVX2: 3x cheaper, same accuracy (`amp_bench tunertest`: 288 cases, 0 wrong, mean 0.41 cent; `tunerfeel` unchanged) |
| Ring-buffer reads used `%`, `floor`, `while` and `sin()` per sample (pitch shifter, tape, rotary, doppler, chorus, delay) | Division-free ring reads (bit-identical), sin²-window table, rotating oscillators |

Passing from the start (to the digit): every RBJ filter at every rate, the talk-box SVF, the tuner's low-pass, the Hilbert pair 60 Hz - 8 kHz (0.7°), **sinh(z) harmonics h3/h5/h7 to 0.01 dB of A^n/n!**, no difference tones in z-mode, delay and tape timing (exact), echo feedback ratio, compressor law (to 0.01 dB against an independent simulation), gate threshold and hysteresis, tremolo depth / rate / power, phaser (all-pass, 0.000 dB), vibrato pitch swing, whammy (0.1 cent), octave (exact), ring sidebands (exact), wah sweep range, rotary horn speed, talk-box vowel formants, cabinet corner and slope, presets carry the pedal order, freeze exemptions.

## 2. Still open (honest)
- **Hilbert pair at 176.4 / 192 kHz below ~70 Hz**: 18° phase error at 41 Hz (1.3° at 82 Hz). The sum-tone-only property loosens for drop-tuned low notes at those host rates. Fix = run the splitter at half rate; not done.
- **Amp 2.0 % of one core at 48 kHz** (8x, ADAA, 3 stages): oversample 4 = 1.4 %, 2 = 1.1 %, ADAA costs 0.66 %, each stage ~0.42 %. These are quality choices, not waste; an "eco" setting is the knob if wanted.
- Compressor has a hard knee and a linear-domain detector (the law itself is exact). Tone stack is three independent filters, not the interacting Fender/Marshall network. Cabinet is a filter model (see the cabinet section of the chat report / the roadmap).
- Chorus / flanger delay values, uni-vibe's all-pass sweep, the envelope filter's cutoff map and the acoustic simulator's body were checked by reading, not by a numeric test.
- The old `ab_render` hash of any amp render with the reverb on changes (the reverb knob means seconds now).

## 3. CPU per pedal, one core, block 64 (the pedal's own cost, floor subtracted)

| pedal | 48 kHz before | 48 kHz now | 192 kHz before | 192 kHz now |
|---|---|---|---|---|
| comp | 0.052 % | 0.052 % | 0.207 % | 0.180 % |
| wah (lfo) | 0.024 % | 0.023 % | 0.087 % | 0.076 % |
| OD tube screamer | 0.139 % | 0.350 % | 0.566 % | 0.754 % |
| OD distortion (hard) | 0.019 % | 0.144 % | 0.074 % | 0.149 % |
| fuzz | 0.429 % | 0.860 % | 1.837 % | 1.142 % |
| octave | 0.284 % | 0.257 % | 1.123 % | 0.084 % |
| amp (3 stages, no cab) | 2.101 % | 2.031 % | 3.925 % | 4.068 % |
| mod: chorus / flanger / vibrato | 0.085 / 0.088 / 0.092 % | 0.055 / 0.062 / 0.058 % | 0.357 / 0.381 / 0.325 % | 0.221 / 0.234 / 0.203 % |
| delay | 0.065 % | 0.036 % | 0.229 % | 0.129 % |
| reverb | 0.124 % | 0.123 % | 0.497 % | 0.488 % |
| tuner | 0.620 % | 0.206 % | 0.674 % | 0.253 % |
| whammy | 0.497 % | 0.179 % | 0.790 % | 0.311 % |
| harmony | 0.491 % | 0.175 % | 0.861 % | 0.364 % |
| tape echo | 0.194 % | 0.070 % | 0.723 % | 0.273 % |
| shimmer | 0.122 % | 0.075 % | 0.486 % | 0.264 % |
| doppler | 0.135 % | 0.066 % | 0.502 % | 0.285 % |
| sinh(z) | 0.667 % | 0.611 % | 2.502 % | 0.802 % |
| every pedal on at once (no amp) | 2.973 % | 2.961 % | 10.413 % | 6.095 % |

The overdrive and the fuzz cost more than before **on purpose**: they were the two pedals that aliased audibly.

## 4. Verified claims about the maths of the planned pedals (numerical prototype)
One note, |z| = 1.5, f = 220 Hz:
- `sinh z`: odd harmonics only (even ones at -156 dB). `cosh z`: even harmonics only **plus a DC of 1** (drop the constant term: cosh z - 1 has none). `e^z`: all of them; all three fall as |z|^n / n!.
- Two notes (330 + 440 Hz): none of the three makes a difference tone (-160 dB). sinh makes the **third-order** sum 2 f1 + f2 only; cosh and e^z make the **second-order** sum f1 + f2 at -8 dB (a loud inharmonic bell tone on most intervals): cosh / e^z are brighter and stranger on chords, sinh is the clean one. The real-signal sinh(x) makes difference tones (2 f1 - f2 at -30 dB): the "mud".
- `z^p` with the unwrapped phase: p = 1/2 gives exactly f/2 (109.9 Hz for 220 Hz), p = 2 gives 2 f, p = 1.5 gives 1.5 f. On a two-note chord, z^0.5 gives each note's sub-octave (110 and 165 Hz for 220 + 330 Hz) with a 220 Hz line 6 dB lower. **So a sub-harmonic is a z^p pedal, not a series one.**
- Chebyshev: at full level h2 / h3 / h5 are exactly the knob values; at half the playing level they collapse (h3 0.198 -> 0.022): the pedal needs a level follower.
- Möbius 1/(1 - r z): h2 / h1 = r, h3 / h1 = r² (a geometric series).
- Sine wavefolder: the harmonics move with the gain (h3 -20 dB at gain 1, h5 -3.6 dB at gain 4): the "blooming" is real.

## Series depth knobs (added after the audit)

Each is a "how many terms / stages / voices" knob on a pedal that already had one fixed depth. The defaults reproduce the old sound exactly (6 stages, 1 voice, sine, 1 tap). None allocates memory: they all reuse the line the pedal already had.

| Knob | Pedal | Range | What it does | Measured |
|---|---|---|---|---|
| STAGES | phaser | 2..12 | all-pass stages in series; N stages = N/2 notches | notches found 1/2-3/3/6-7 for N = 2/4/6/12; wet path 0.00 dB |
| SPREAD | phaser | 0..1 | stage frequencies fanned out over 2^(+-spread), notches move apart | same counts, wet path 0.00 dB |
| VOICES | chorus, flanger | 1..4 | voices read from the same line at phase 2 pi v / V, right side half a step on | level moves 0.01 dB across 1..4 voices |
| SHAPE | tremolo, chorus, flanger, phaser | 0..1 | LFO = sin + shape * (sin3p/3 + sin5p/5 + sin7p/7), divided by its own peak | tremolo depth 14.0 dB at every shape, level spread 0.00 dB |
| TAPS | delay | 1..4 | taps at k/N of the time, each 0.6 down on the next, feedback from the last | every tap within 10 % of its time and level, nothing elsewhere |

CPU at 48 kHz (own cost): phaser 6 stages 0.078 %, 12 stages + spread 0.139 %; chorus 1 voice 0.084 %, 4 voices 0.325 %; tremolo shaped 0.061 %; delay 4 taps 0.083 %.
Not done yet: octave -2, OD/fuzz asymmetry series (they touch the oversampled path and need their own aliasing runs).
