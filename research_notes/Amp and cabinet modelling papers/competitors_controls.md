# Competitor amp/cab simulator controls and features (2025-2026)

Note on method: Fractal's wiki and forum returned HTTP 403 to automated fetch, and the Kemper manual was not reachable. Where a finding comes from prior (pre-session) knowledge rather than a page fetched this session, it is marked **[unverified, prior knowledge]** and belongs to the gaps, not to the cited findings.

## Fractal Axe-Fx III / FM9: amp block Advanced and cab block

### Takeaway
Fractal shows the deepest physical controls of any product. It models the power supply (sag as source resistance, B+ time constant as capacitance), bias excursion, the output transformer and the speaker impedance load. Since firmware 22 it has also had "Dyna-Cab", a cab mode where the mic can be placed freely, plus Room/Air.

### Cited Findings
- Supply Sag sets the virtual power supply's source resistance. B+ Time Constant sets its capacitance. Raising Sag with the time constant fixed lowers the effective capacitance — [Fractal forum](https://forum.fractalaudio.com/goto/post?id=1320148)
- The typical B+ time constant is about 10 ms (RC of the supply). This is a developer explanation quoted on the forum — [Fractal forum](https://forum.fractalaudio.com/goto/post?id=608730); the range is 0-100 ms — [Fractal forum](https://forum.fractalaudio.com/threads/b-time-constant-comparison-to-guitar-rig-5s-response-question.150621)
- Sag: higher means more B+ droop and a looser feel, lower means tighter — [Axe-Fx II manual](https://manuals.online/fractal/amplifier/axe-fx-ii/user-manual/23kve)
- Bias Excursion is separate from the supply controls — [Fractal forum](https://forum.fractalaudio.com/goto/post?id=2195261)
- Users asked for and got Power Amp on/off split from Supply Sag amount — [Fractal forum](https://forum.fractalaudio.com/threads/divide-supply-sag-into-power-amp-on-off-and-supply-sag-amount.172981/)
- Firmware 22 added Dyna-Cab. The Cab block now has Legacy and Dyna-Cab modes, and Dyna-Cab lets the mic be placed freely — [Premier Guitar](https://www.premierguitar.com/news/fractal-audio-axe-fx-iii-firmware-v22); [Fractal forum FW22](https://forum.fractalaudio.com/threads/axe-fx-iii-firmware-22-00-release.195047)
- Dyna-Cab has "Proximity Freq". The Cab block has Room/Air parameters, including Room level and Room Diffusion. The Amp block has "Auto Dyna-Cab Impedance", so the amp's speaker impedance curve follows the chosen cab type — [Fractal forum beta threads](https://forum.fractalaudio.com/goto/post?id=2402216); [Fractal forum](https://forum.fractalaudio.com/threads/axe-fx-iii-firmware-22-00-public-beta-beta-6.193187/page-45)
- The official parameter reference is the Blocks Guide PDF — [Fractal Blocks Guide](https://www.fractalaudio.com/downloads/manuals/fas-guides/Fractal-Audio-Blocks-Guide.pdf) (not parsed this session)

### Inferences
- Fractal ties the amp's speaker impedance to the cab choice. That is the main architectural idea our ENCLOSURE/SPEAKER and RESONANCE/PRESENCE controls lack: the power amp's load is not linked to the cab.

### Gaps
- **[unverified, prior knowledge]** Other Advanced amp parameters, with their physical meaning:
  - Input Trim: level into the first stage.
  - Depth: the resonance (low-frequency) boost from NFB shaping.
  - Master Volume Trim.
  - Supply Type: AC or DC.
  - B+ Voltage.
  - Bias Excursion.
  - Transformer Match: the turns ratio, which changes headroom.
  - Transformer Drive: core saturation.
  - Transformer LF/HF: the bandwidth corners.
  - Speaker Impedance Curve: the load the power amp drives.
  - Speaker Drive, Speaker Thump and Speaker Compression: speaker cone nonlinearity and thermal compression.
  - Preamp CF Compress, CF Hardness and CF Time: cathode-follower clipping.
  - Triode 1/2 Plate Freq: the plate RC bandwidth.
  - Preamp Bias and Hardness.
  - Bright Cap: the value of the cap across the volume pot.
  - Negative Feedback.
  - Presence/Depth frequencies.
  - Power Tube Grid Bias.
  - Preamp Sag.
  - Character / Character Frequency.
  - "Dynamics" (expansion/compression).
  - Input Dynamics.
  - Low Cut and High Cut on the input.
  - Cab block: Preamp mode (mic preamp coloration), Proximity, Room/Air.

  None of these could be confirmed from a primary source because Fractal pages returned 403.

## Kemper Profiler

### Takeaway
Kemper exposes "feel" macros rather than component values. On the amp: Definition, Clarity, Power Sag, Pick, Tube Shape, Compressor and Direct Mix. On the cab: High Shift, Low Shift and Character, which reshape the cab's response.

### Cited Findings
- The adjustable parameters include Definition, Clarity, Pick, Tube Shape, Character, Pure Cabinet and Clean Sensing — [Sound On Sound](https://www.soundonsound.com/node/4904637?page=2)
- Power-supply sag, tube bias and picking definition give a "really useful degree of fine tuning" — [Sound On Sound](https://www.soundonsound.com/node/4904637?page=2)
- The stack section adjusts definition, power sag, pick attack and compression — [Guitar World](https://guitarworld.com/magazine/review-kemper-profiling-amp)
- Pick controls pick attack independently of gain — [Make'n Music](https://www.makenmusic.com/products/kemper-amps-profiling-amplifier-black)
- Users say Clarity reduces mic "mud". At maximum on high gain, low notes lose punch but chord notes become clearer — [Kemper forum](https://www.kemper-amps.com/forum/thread/5712-how-much-tweaking-on-the-kpa-s-included-profiles-are-you-doing/)
- High Shift in the Cabinet section "can change so incredibly much" — [Kemper forum](https://www.kemper-amps.com/forum/thread/5712-how-much-tweaking-on-the-kpa-s-included-profiles-are-you-doing/)
- Sag and Tube Shape are heard mostly at higher gain — [Kemper forum](https://forum.kemper-amps.com/forum/thread/15744-sagging-tube-shape-etc-seem-to-have-no-effect)

### Inferences
- Pick (a transient restore after distortion) and Clarity (a pre-distortion low/mid "unmudding") have no direct counterpart in our controls.
- Cab High Shift and Low Shift are formant-style stretches of the speaker response. They are cheap to add as frequency-warp controls on our SPEAKER voicing.

### Gaps
- Kemper's reference manual was not fetched, so the exact definitions and ranges are unverified. **[unverified, prior knowledge]**
  - Definition is a pre/post-distortion tilt EQ.
  - Direct Mix blends unprocessed signal into the amp.
  - Clean Sensing trims the level of clean profiles.

## Line 6 Helix (and Helix Stadium)

### Takeaway
Helix amp blocks add "deep" parameters to the standard knobs (Drive, Bass/Mid/Treble, Presence, Ch Vol, Master): Sag, Hum, Ripple, Bias and Bias X. The cab block has Mic, Position, Distance (1-12 in), Angle (0/45°), Low/High Cut, Level, Pan and Delay with an Auto air delay. Legacy Helix cabs also have Early Reflections.

### Cited Findings
- Sag is the recovery time of the rectifier and output tubes after heavy demand. It gives a compression-like softness and then a swell.
- Bias sets the output-tube operating point. Hot gives earlier, warmer breakup. Cold gives a tighter, punchier sound with more headroom.
- Bias X sets bias excursion: under hard drive the bias shifts, giving gnarlier crossover distortion.

  Source for all three: [Line 6 blog, Dave Hunter](https://blog.line6.com/?p=5222)
- Ripple adds non-musical distortion to the power amp at distorted settings. Hum adds a low-level low-frequency signal — [Helix Stadium Native manual](https://manuals.line6.com/helix-stadium-native/live/amp-and-preamp-blocks)
- Bias and Bias X interact with input level, drive, sag and master — [Sweetwater inSync](https://www.sweetwater.com/insync/understanding-helix-amp-parameters/)
- Cab parameters:
  - Mic, Position (center to edge), Distance (1.00-12.00" in 1/4" steps), Angle (0° on-axis, 45° off-axis).
  - Low Cut, High Cut, Level, Pan.
  - Delay, where "Auto" approximates the air delay for the mic distance.
  - With an IR loaded: Polarity, Delay, Mix and Level/Pan for blending two cabs or IRs.

  Source: [Helix Stadium manual](https://manuals.line6.com/en/helix-stadium/rev-b-v1.2/cab-blocks)
- Early Reflections gives a broad, small boost at 300-500 Hz and adds some reverb. Distance gives mid boosts and cuts and a low roll-off of 6-12 dB — [Line 6 forum](https://line6.com/support/topic/35760-assorted-helix-miccab-trivia/)

### Inferences
- Gaps against our controls:
  - Bias X (dynamic bias shift).
  - Ripple and Hum (PSU artifacts).
  - High Cut on the cab.
  - Per-mic Pan, Delay and Polarity for two-mic blending.
  - Automatic time-of-flight delay tied to DISTANCE. Without it, two mics at different distances comb-filter, which is realistic.

### Gaps
- No measured data on how Ripple is implemented.

## Neural DSP Archetype plugins (and other plugin vendors)

### Takeaway
Neural plugins have fewer controls per amp. Each plugin has 3 amp channels with plain knobs and a 9-band GEQ. The workflow layer is strong: a global Input, Gate, Transpose, Doubler, Output and Mono/Stereo input; a per-mic cab with Position, Distance, Level, Pan, Room and Phase plus a Custom IR; presets with locking; MIDI Learn; undo/history; tuner/metronome; and fixed window sizes.

### Cited Findings
- Archetype: Misha Mansoor X controls:
  - Global: Input, Gate, Transpose ±12 st, Mono/Stereo input, Doubler (mono only) and Output, with lock-across-presets, undo/redo and history.
  - Amps:
    - Clean channel: Boost, Voice, Gain, B/M/T, Presence, Master, Output.
    - Rhythm and Lead channels: similar knobs.
    - Each amp has a 9-band GEQ (±12 dB) with HPF/LPF.
  - Cab: Mic selector or Custom IR (WAV), with Position, Distance, Mic Level, Pan, Room Send/Level and Phase per mic.
  - Other: MIDI Learn and a mappings window; tuner and metronome; 5 window sizes.

  Source: [Neural DSP manual](https://neuraldsp.com/manual/archetype-misha-mansoor-x)
- Gojira X:
  - The cab section has hundreds of IRs and six movable virtual mics, plus a link button that pairs each amp with its cab.
  - The X update added Transpose, Doubler, metronome and tuner.

  Sources: [Neural DSP](https://neuraldsp.com/news/introducing-archetype-gojira-x); [Guitar World](https://guitarworld.com/news/neural-dsp-archetype-gojira-x)
- BIAS X has 27 cabinets and an IR loader that blends two user IRs. It also uses far more CPU, reported at about 5-6x its predecessor — [rekkerd](https://rekkerd.org/review-bias-x-ai-powered-guitar-tone-creation-platform-by-positive-grid/); [KVR](https://www.kvraudio.com/product/bias-x-by-positive-grid/reviews)
- Two Notes Genome combines amp models, IR cabs and third-party captures, with latency and oversampling settings. Genome 2.0 adds Capture Studio — [Guitar Player](https://guitarplayer.com/reviews/two-notes-genome-amp-modeling-software); [Sound On Sound](https://www.soundonsound.com/news/two-notes-unveil-genome-20)
- AmpliTube 5 has a scalable GUI and split signal paths for 2-3 amps — [MusicRadar](https://www.musicradar.com/reviews/ik-multimedia-amplitube-5); [guitargearfinder](https://guitargearfinder.com/?p=5710)

### Inferences
- Common workflow features we should check we have:
  - Input calibration/trim and output.
  - A global gate before the amp.
  - Channels (clean/rhythm/lead) with a boost switch.
  - A post-amp GEQ with HPF/LPF.
  - A custom IR loader with phase and pan.
  - Doubler/stereo.
  - Tuner.
  - Presets with locks, A/B, undo, MIDI learn.
  - Resizable UI.
  - An oversampling/quality switch.

### Gaps
- STL Tones, UA (UAFX/Dream/Ruby) and ToneX parameter lists were not fetched.
- The oversampling options of AmpliTube and ToneX were not found.

## Metal "tight chug" practice

### Takeaway
The standard recipe is a Tube Screamer-style boost in front (gain low, level high, which cuts lows before the amp), a gate before the amp (sometimes a second one after), a tight/low cut before distortion, controlled depth/resonance, V30 cabs, and a close mic near the cap edge. Sag is set low and bias cold for tightness.

### Cited Findings
- Cold bias gives a tighter, punchier sound with more headroom — [Line 6 blog](https://blog.line6.com/?p=5222)
- Lower sag gives a tighter feel — [Axe-Fx II manual](https://manuals.online/fractal/amplifier/axe-fx-ii/user-manual/23kve)
- Neural's Archetype plugins (Gojira, Misha Mansoor) put the gate globally at the input, before the amp — [Neural DSP manual](https://neuraldsp.com/manual/archetype-misha-mansoor-x)

### Inferences
- We already have TIGHT, GATE, SAG, BIAS, RESONANCE and boost pedals. The likely missing pieces are:
  - Dual gate placement: input detection keying a post-amp gate.
  - A Kemper-style Pick/transient control.
  - Linked speaker impedance, so RESONANCE follows the cab.

### Gaps
- No primary source was fetched for the TS-boost and V30/mic-placement conventions. They are widely held community practice. **[unverified]**

## Gap list: controls our amp+cab likely lacks (with physical meaning)

These are inferences from the findings above. Items marked * are unverified because they come from prior knowledge.

1. **Bias excursion (Bias X)**: when the grids are driven hard, grid current charges the coupling caps and shifts the bias colder. This gives crossover distortion and a "blooming" feel (Line 6).
2. **B+ time constant / supply capacitance**: separate from SAG resistance. It sets how fast the supply recovers (Fractal).
3. **Supply ripple and hum**: 100/120 Hz ripple modulating B+, and mains hum injection (Helix).
4. **Speaker impedance curve linked to the cab***: the power amp drives a frequency-dependent load (cone resonance around 80-120 Hz and voice-coil inductance rise). This interacts with NFB, presence and resonance (Fractal Auto Dyna-Cab Impedance).
5. **Output transformer match/drive/LF/HF***: core saturation at low frequencies, plus bandwidth limits.
6. **Speaker drive/compression/thump***: cone excursion nonlinearity and voice-coil thermal compression.
7. **Cathode follower compress/hardness and triode plate frequency***: CF clipping and the bandwidth of each stage.
8. **Bright cap value / Input trim / Depth***.
9. **Pick (transient restore) and Clarity/Definition** (Kemper).
10. **Cab High Shift / Low Shift / Character** (Kemper): spectral warp of the speaker response.
11. **Cab High Cut, per-mic Pan, Polarity, Delay with automatic air delay, Mix with a dry signal** (Helix).
12. **Early reflections / Room diffusion / Air, and Proximity amount and frequency** (Helix, Fractal).
13. **Custom IR loader blending 2 IRs** (Neural, BIAS X, Helix).
14. **Workflow**:
    - Amp channels with a boost switch.
    - Post-amp GEQ with HPF/LPF.
    - Doubler.
    - Transpose.
    - Tuner.
    - Preset locks, undo/history, MIDI learn.
    - Resizable UI.
    - Oversampling/latency settings (Neural, Genome).
