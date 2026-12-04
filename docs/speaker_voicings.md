# Speaker voicings: from a measured curve to the cabinet

The cabinet's speakers (SPEAKER selector: Vintage 25, Modern 60, British 75, Alnico blue, Jazz 12, Bass 10) are
estimated until a **fitted voicing** is given for them. A fitted voicing replaces the estimate with a real speaker's
response: its resonance, its top roll-off and up to 24 peaks and dips (the fine 1-6 kHz breakup structure).
Everything else in the cabinet (mic position, distance, angle, the second mic, room, the knobs) stays the same and
works on top of it. The amp's speaker load follows the fitted resonance too.

## 1. Get a curve

A text file with one `frequency, dB` pair per line (comma, semicolon, space or tab between them), for example:

```
50, -12.0
100, 1.5
...
8000, -20.0
```

Sources, best first:
- **Your own measurement**: the speaker in its cabinet, a measurement mic on axis at 30-50 cm, a sine sweep (Room EQ Wizard
  exports exactly this format).
- **A manufacturer's chart** (Celestion and others publish response charts as images): trace it with a plot digitiser
  (e.g. WebPlotDigitizer) and export the points.
- **An impulse response you have the right to use**: its magnitude response (REW: import the IR, export the frequency
  response). Only the curve's shape is used; the IR itself is not shipped.

## 2. Fit it

One curve:

```
amp_bench.exe . fitspeaker spk1.txt curve.csv
```

A whole cabinet, measured at several microphone places (best): give each curve its place, `@position,distance`
(position 0 = the dust cap .. 1 = the cone's edge; distance in cm). What our microphone geometry adds at each place is
taken off each curve, and the speaker is fitted to what they agree on, so the cabinet matches at every place:

```
amp_bench.exe . fitspeaker spk1.txt cap_3cm.csv@0,3 mid_5cm.csv@0.5,5 edge_8cm.csv@0.9,8
```

(Proven: a hidden speaker recorded at 3 places was recovered to 0.07 dB, also at a 4th place the fitter never saw.)

It prints the fitted resonance, roll-off, the number of peaks/dips and the error (dB RMS over 50 Hz - 10 kHz, the curve
1/12-octave smoothed). Under ~1 dB is the target. `amp_bench.exe . fitselftest` checks the fitter itself.

## 3. Install it

Put the file in a folder `speakers` next to the amp (`lepp.dll`), named for the speaker it replaces:
`spk1.txt` Vintage 25, `spk2.txt` Modern 60, `spk3.txt` British 75, `spk4.txt` Alnico blue, `spk5.txt` Jazz 12,
`spk6.txt` Bass 10. It is read when the amp starts. Remove the file to go back to the estimate.

## Microphones

The same idea for the four microphone types: a folder `mics` next to the amp, `mic1.txt` (dynamic cardioid),
`mic2.txt` (large dynamic), `mic3.txt` (ribbon), `mic4.txt` (condenser), fitted to the microphone's datasheet curve:

```
hp 45              # its low cut (Hz)
lp 15000           # its top (Hz)
beta 0.5           # its pattern: 0 omni, 0.5 cardioid, 1 figure-8 (sets its proximity effect)
axis -9            # how much it darkens at 90 degrees off its axis (dB at 4 kHz)
peak 5000 4.5 1.5  # up to 16 peaks/dips: Hz, dB, Q
```

## File format

```
# comments
fs 75.0            # the resonance (Hz)
res 4.0 1.2        # its hump: dB, Q
lp 5200            # the 4th-order top roll-off (Hz)
peak 2500 4.5 2.0  # up to 24: Hz, dB (negative = a dip), Q
```
