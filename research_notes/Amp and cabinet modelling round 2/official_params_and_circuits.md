# Official amp/cab parameter definitions and classic amp circuit values

Method note: Fractal Blocks Guide PDF was downloaded normally and its text extracted (pages 11-19). Fractal wiki returned 403 (skipped). Line 6 manual page returned 404 and Sweetwater 403 (skipped). Kemper: only an Italian-language Kemper manual (Shopify-hosted copy) was text-readable; English quotes below are my translation. Anything without a source is in Gaps or marked UNVERIFIED.

## Fractal Audio Amp block parameters (Axe-Fx III / FM9 / AM4, Blocks Guide)

### Takeaway
Fractal exposes a full component-level model: preamp triode bias/hardness/plate-cap filters, cathode follower, tonestack type/location/freq, power tube type/bias/knee, NFB with presence/depth frequencies, supply sag with B+ time constant and AC ripple, output transformer (match, drive, LF/HF bandwidth), and a speaker impedance curve (LF res freq/Q, HF res, HF slope) plus speaker drive/thump/compression/compliance/thermal time constant. The guide gives definitions and a few numeric anchors, but no full ranges or units for most controls.

### Cited Findings (all from [Fractal Audio Blocks Guide](https://www.fractalaudio.com/downloads/manuals/fas-guides/Fractal-Audio-Blocks-Guide.pdf), pp. 11-19)
Main/preamp:
- **Input Trim**: gain ahead of the model that does not interact with surrounding circuitry; 0.5 approximates a "Low"/-6 dB input.
- **Bright Switch / Bright Cap**: treble peaker; Bright Cap value sets its effect, higher = brighter. **Master Vol Cap** = bright cap across the master pot.
- **Presence**: HF shaping via the NFB circuit. **Depth**: LF boost via the NFB circuit. **Presence Frequency / Depth Frequency** (Advanced) move the corner frequencies.
- **Master Volume**: sets how hard the virtual power amp is driven. **Master Vol Trim**: rescales the range (>1.0 = more PA gain). **Master Vol Location**: PRE-PI (most amps), POST-PI (e.g. Class-A/AC30 types), PRE-TRIODE.
- **Headroom Meter**: internal power-amp voltage in dB relative to clipping.
- **Definition** (Input EQ): tilt EQ before the preamp. **Low Cut / High Cut** at the preamp input. **Cut Switch**: reduces lows at the input. **Fat Switch**: shifts tonestack centre frequency.
- **Saturation Switch/Drive**: mod between preamp and tonestack (extra clipping stage).
- **Tonestack Type**: passive stacks with exact frequency/phase response of the originals; can be swapped between amps; "ACTIVE" = +/-12 dB non-interacting. Full passive treble on a high-gain British model equals about +5 dB active. **Tonestack Freq**: centre frequency. **Tonestack Location**: PRE (input), PRE-MID (after first stage), MID (between last two triodes), POST (between preamp and power amp), END (after power amp).
- **Preamp Sag**: ON = integrated head/combo (preamp B+ sags with power amp); OFF = separate preamp/power amp.
- **Preamp Tube Hardness**: how sharply triodes saturate; higher = less steep overtone decay, more "sparkle".
- **Triode 1 / Triode 2 Plate Freq**: low-pass cutoff of the last two triodes, modelling a cap across the plate resistor.
- **Preamp Bias**: bias of the last triode; around 0 = mostly odd harmonics, moving away from 0 = more even.
- **Bias Excursion**: how far the last triode's bias shifts when overdriven (grid-conduction blocking-style shift), changing even/odd balance across attack and decay.
- **Cathode Follower Compression** and **Cathode Follower Harmonics** (higher = more tube interaction, softer distortion).
Power amp:
- **Power Tube Type**: list includes 6L6GC, EL34, EL84, 6V6GT, KT66, KT77, KT88, 6550, 5881, 300B, 6CA7, 6973, 6AQ5, TRANSISTOR.
- **Power Tube Grid Bias**: lower = toward Class B, higher = toward Class A. Replaced by **Cathode Resistance** (higher = more negative bias, more crossover distortion) and **Cathode Time Const** on cathode-biased types.
- **Power Tube Hardness**: adjusts each tube's knee voltage; higher hardness = lower knee = more abrupt clipping.
- **Negative Feedback (damping)**: higher = cleaner power amp, harder clipping transition, flatter wider response; lower = earlier softer breakup and a scooped response that follows the speaker impedance curve. NFB > 0 reduces speaker-resonance effects. **NFB Compensation** keeps level constant.
- **Transformer Matching**: effective primary impedance relative to nominal 1.0; 0.9 = about 10% lower (more open, harsher distortion); higher = more compression, smoother clipping.
- **Speaker Impedance**: ratio of speaker to tap; 0.5 = 4 ohm on 8 ohm tap, 2.0 = 16 ohm on 8 ohm tap.
- **Power Tube Mismatch** (0 = matched), **PI Bias Excursion**, **Pwr Tube Bias Excursion**, **Master Bias Excursion** (scales all, usually 100%).
- **Plate Suppressor Diodes**: on/off flyback diodes that reduce fizz (e.g. Trainwreck).
- **Bias Trem Frequency/Depth**: bias-modulation tremolo.
Power supply:
- **Supply Sag**: power-supply impedance; more droop and compression; interacts with Master (little effect unless PA pushed).
- **B+ Time Constant**: speed of supply response; fast = sag on pick attack then compress; too fast = excess AC ripple and ghost notes. B+ meter shows dB relative to idle.
- **Supply Type** AC/DC, **AC Line Frequency** 50/60 Hz: AC rectification ripple modelled.
- **Variac**: relative mains voltage (level-compensated).
- **Screen Frequency, Screen Q**: resonant frequency and Q of the power tube screen-supply filter.
Speaker/transformer:
- **LF Resonance Freq, LF Resonance Q, LF Resonance**; **HF Resonance Freq, HF Resonance**.
- **HF Slope**: voice-coil inductance behaviour; typical speakers 3.0-4.5, about 3.7 typical.
- **Cabinet Resonance**: scales the chosen impedance curve. **Speaker Impedance Curve**: 90+ measured curves; **Auto DynaCab Impedance** matches curve to cab.
- **Speaker Drive**: speaker cone distortion/compression; **Speaker Breakup** SOFT/MEDIUM/HARD.
- **Speaker Thump**: dynamic LF kick; 5.0 = amp driving speaker of the same power rating; reset 1.5 = lower-power amp on higher-power speaker.
- **Speaker Compression**: real guitar speakers compress 3-6 dB; default gives about 3 dB; set 0 with a real tube power amp + cab. **Speaker Time Constant**: voice-coil thermal time constant (attack/release of compression).
- **Speaker Compliance**: nonlinear suspension; 50% typical default.
- **Transformer LF / HF**: output transformer bandwidth. **Transformer Drive**: core saturation; higher = smaller transformer.
Dynamics:
- **Input Dynamics** (below 0 compress, above 0 expand); **Output Compression** with OUTPUT / FEEDBACK / GAIN ENHANCER types.

### Inferences
- A physically based model can map one-to-one onto these: last-stage triode bias + grid-conduction bias shift, plate-cap LPF per stage, CF soft clip, passive TMB stack with movable location, PI + power tubes with knee/bias, NFB loop whose presence/depth corners act on a reactive speaker load, RC supply with rectifier ripple, OT HP/LP + saturation, speaker thermal compression.
- "Hardness" in Fractal is effectively a knee-sharpness of the tube transfer curve, separately for preamp and power tubes.

### Gaps
- Numeric ranges/units for most parameters (e.g. B+ Time Constant, Supply Sag, Triode Plate Freq) are not in the Blocks Guide; the Fractal wiki holds them but returned 403.
- Axe-Fx III Owner's Manual not read separately (the Blocks Guide is the parameter reference).

## Line 6 Helix amp and cab parameters

### Takeaway
Helix exposes a small "deep" set: Sag, Bias, Bias X, Hum, Ripple, plus Master. Only secondary sources were reachable; definitions are consistent but not official text.

### Cited Findings
- **Bias**: "Adjusts the bias of the power amp tubes, altering tonality and distortion characteristics" (Helix Stadium manual, as quoted in search results; page returned 404 on fetch, so UNVERIFIED wording) — [Line 6 manual](https://manuals.line6.com/helix-stadium-native/live/amp-and-preamp-blocks)
- **Ripple**: like Hum, adds non-musical distortion to the power amp at distorted settings; ripple in real amps comes from the power supply — same Line 6 page (UNVERIFIED wording) and [Sweetwater](https://www.sweetwater.com/insync/understanding-helix-amp-parameters/)
- **Hum**: mixes in controllable heater/supply hum for a "real amp" sound — [Sweetwater](https://www.sweetwater.com/insync/understanding-helix-amp-parameters/)
- **Sag**: amount of virtual supply voltage sag when pushed — [Komposition101 tutorial](https://komposition101.squarespace.com/blog/mastering-amp-parameters-on-line6-helix)
- **Bias X**: how much the power tube bias shifts when driven hard — [Line 6 forum](https://line6.com/support/topic/54653-bias-bias-x-sag-technical-questions); Line 6 blog explainer by Dave Hunter exists: [Line 6 blog](https://blog.line6.com/?p=5222)
- Bias and Bias X interact with input level, drive, sag and master — [Sweetwater](https://www.sweetwater.com/insync/understanding-helix-amp-parameters/)

### Inferences
- Helix Bias X corresponds to Fractal's Pwr Tube Bias Excursion; Sag to Supply Sag; Ripple/Hum to Fractal's AC supply + ripple.

### Gaps
- Official Helix 3.x manual text, ranges (Helix deep params are typically 0-10; UNVERIFIED) and cab parameters (Mic, Distance, Low/High Cut, Early Reflections, Angle, Position) could not be fetched.

## Kemper Profiler parameters

### Takeaway
Kemper's controls are perceptual, not component-level: Definition (preamp distortion "fingerprint"/age), Power Sagging, Pick, stack Compressor, Tube Shape; cab High Shift/Low Shift/Character.

### Cited Findings (Italian Kemper manual, my translation — [Kemper manual copy](https://cdn.shopify.com/s/files/1/0396/3661/files/Kemper_Manual_Basic.pdf), pp. 37-39, 65-66)
- **Definition**: controls how the preamp distorts in saturation, "the characteristic fingerprint of the preamp". Left = woody, dull, bluesy, limited dynamics; centre = full, creamy, wide dynamics; right = bright, interactive, boutique. Profiling sets it automatically; can "modernise" a vintage profile or vice versa.
- **Power Sagging**: models interaction of the guitar signal with the gain stage ("tubes breathing"); above 50% goes beyond what a real tube amp can do; at maximum, clean notes get louder than distorted ones (extends dynamic range). Default 0 after profiling.
- **Pick**: level and brightness of pick attack independent of sustain; negative values soften attack.
- **Stack Compressor**: part of the simulated amp; boosts only clean signals, distorted signals unaffected.
- **Tube Shape**: power-tube-type harder distortion; if the reference amp gives more HF distortion at light drive, set Tube Shape to 9.0.
- **Cab High Shift / Low Shift**: shift cabinet formants (high/low), simulating changing the speaker size.
- **Cab Character**: clockwise boosts lows and highs and accentuates presence; anticlockwise flattens peaks and dips toward an analog-speaker-sim response.

### Inferences
- High/Low Shift behave like frequency-warping the cab IR's resonances; Character like scaling the deviation of the IR magnitude from a smoothed version.

### Gaps
- Clarity, Tube Bias, Direct Mix definitions not found in readable sources; no ranges/units found.

## Classic amp circuit values

### Takeaway
Reliable text sources found for JCM800 2203 and Soldano SLO-100; the others are from my prior knowledge and marked UNVERIFIED — check against the factory schematics before use.

### Cited Findings
JCM800 2203 — [Rob Robinette](https://robrobinette.com/How_the_Marshall_JCM800_Works.htm):
- Inputs: High 1M, Low 68k grid stoppers. V1B cathode 2.7k // 0.68uF. Cold clipper V1A cathode 10k unbypassed (Soldano uses 39k). V2A cathode 820 ohm.
- Gain pot 500k with 470k attenuator; bright cap 470pF (variants 100-470pF); 470k mixer; coupling 22nF (some 2.2nF).
- Cathode follower V2B drives TMB stack; tone slope resistor 33k-56k ([Ampbooks](https://ampbooks.com/mobile/classic-circuits/JMP50-1987) notes 56k to 33k change).
- Master volume 1M pre-PI. PI: long-tail pair, 470 ohm shared cathode resistor, 22nF input cap.
- NFB resistor 100k from 4 ohm tap (Bassman 56k from 2 ohm). Presence pot 22k with 4.7k parallel resistor and 0.1uF cap (some 0.68uF).
- Power: 2x EL34 (50W) / 4x (100W) or 6550 (US); screen resistors 1k 5W; grid leaks 220k (150k US); solid-state rectifier.

Soldano SLO-100 — [Rob Robinette](https://robrobinette.com/How_the_Saldano_SLO-100_Works.htm), [Ampbooks SLO feedback](https://ampbooks.com/mobile/amp-technology/slo-feedback):
- Stages: 220k plate load / 1.8k cathode // 1uF (partial bypass); stage 2 100k plate; cold clipper 39k unbypassed with 1nF across plate load; coupling 22nF throughout.
- OD gain 500k with 470k attenuator, 2nF treble peaker, 1nF bright cap; clean channel 2.2M attenuator + 120pF.
- Tone stack: same as JCM800 but 47k slope resistor. DC-coupled cathode follower drives the FX send.
- PI: long-tail pair, 10k tail, 470 ohm shared cathode, 47pF across plates; PI coupling caps 47nF.
- NFB: 39k (SLO-50: 47k), divider 4.7k/39k gives feedback ratio 0.108 (-19 dB) at HF; Presence 25k with 0.1uF; Depth 1M with 4.7nF fed from 4 ohm tap; about 7 dB control range, crossover near 600 Hz.
- Power: 4x 6L6GC, 2.2k primary OT (SLO-50: 2x 6L6GC, 4.4k); solid-state rectifier.

Peavey VTM (related to 5150 family stack style) — [Ampbooks Peavey](https://ampbooks.com/mobile/classic-circuits/peavey/): Bassman-style TMB; MID switch adds 1nF across a 470pF treble cap.

UNVERIFIED (prior knowledge, no source fetched this round):
- Peavey 5150: 5x 12AX7 preamp, cascaded cold-clipping stages, tone stack after the gain stages (post-distortion), 4x 6L6GC, solid-state rectifier, LTP PI, Resonance (depth) and Presence controls.
- Mesa Dual Rectifier: 5x 12AX7, Mark/Fender-style TMB after gain stages, LTP PI, 4x 6L6GC, selectable 5U4 tube rectifier / silicon diode ("Rectifier tracking"), "Bold/Spongy" (variac-like B+ reduction).
- Fender Twin Reverb (AB763): 100k plate / 1.5k // 25uF cathode first stages, preamp-first tone stack (250pF treble, 100k slope, 0.1uF/0.047uF), LTP PI with 82k/100k plates, NFB 820 ohm with 47 ohm to ground, 4x 6L6GC, B+ about 460-470V, solid-state rectifier, about 2k primary.
- Vox AC30 (Top Boost): EF86 or 12AX7 preamp, cut control post-PI, cathode-biased 4x EL84 (shared 50 ohm cathode resistor), no global NFB, GZ34 tube rectifier, B+ about 320-350V, primary about 3.5k-ish.

### Inferences
- High-gain amps here share: 2-4 cascaded 12AX7 stages, one cold-biased clipper (10k-39k cathode), 22nF couplings with small treble peakers (470pF-2nF), cathode-follower-driven TMB stack between preamp and PI, LTP PI, NFB 39k-100k with presence (about 0.1uF / 5-25k) and sometimes depth (about 4.7nF / 1M), 2-4 6L6/EL34, solid-state rectification (except Rectifier option, AC30).

### Gaps
- Full tone stack values (treble cap, bass/mid caps, pot tapers) for each amp; B+ voltages and filter caps for 2203 and SLO; factory schematics for 5150, Dual Rectifier, Twin, AC30 were not read this round.
