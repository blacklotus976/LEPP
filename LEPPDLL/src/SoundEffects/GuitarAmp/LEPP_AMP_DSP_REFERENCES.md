# Lepp-Amp: the maths of the current build, and whether it is done right

Covers the code in this folder (`AmpEffect.cpp/.h`, `AmpPedals.h`) plus `../AmpDsp.h`, `../AntiAlias.h` and `../Eq/` (Lepp-Eq), as of 2026-11-15.
Each item: **what the code does → the published maths behind it → verdict.**

Verdicts: ✅ done properly · 🔧 small defect (listed, not fixed yet) · ⬆ correct but could be more realistic.
Links: a direct link where one was checked; otherwise a Google Scholar search for the exact title (always opens the paper's listing).

How it was checked:
- reading the code against the papers;
- measuring with `tests/amp_bench.cpp` modes:
  - `same`, `alias`, `eq`, `heap`, `stress`, `pedalcpu`;
  - `tunertest`, `tunerfeel`;
  - `commute`, `chainshuffle`, `limitsame`;
- `tests/tuner_nsynth.cpp`, on real NSynth guitar notes.

---

## 1. The amp

### 1.1 Input
- **DC / rumble high-pass**: 35 Hz, 2nd-order (RBJ biquad).
  - Maths: Bristow-Johnson, *Audio EQ Cookbook*, [W3C copy](https://www.w3.org/TR/audio-eq-cookbook/).
  - ✅
- **Amp input gate**: 10:1 downward expander written as (env/thr)⁹ (the same law in linear form, no log/pow), −60 dB floor, 0.3 ms attack. Runs at the base rate before oversampling.
  - Maths: Reiss & McPherson, *Audio Effects: Theory, Implementation and Application* (2014), [Scholar](https://scholar.google.com/scholar?q=Audio+Effects+Theory+Implementation+and+Application+Reiss+McPherson).
  - ✅

### 1.2 Oversampling of the nonlinear core
- **What it does:** 8× below 88.2 kHz, 4× below 176.4 kHz, 2× above, so the shapers always run at ~350–400 kHz. Minimum-phase polyphase stages: ~0.1 ms instead of ~1.6 ms linear-phase. Measured: 9 samples of total amp delay at 48 kHz.
- **Maths:**
  - Vaidyanathan, *Multirate Systems and Filter Banks* (1993), [Scholar](https://scholar.google.com/scholar?q=Multirate+Systems+and+Filter+Banks+Vaidyanathan);
  - minimum-phase design: Oppenheim & Schafer, *Discrete-Time Signal Processing*.
- ✅ Image rejection measured in `recording_tests` / `amp_bench alias`.

### 1.3 Preamp
- **Cascaded biased tanh stages** (1–5): u = y·d + bias; y = (tanh(u) − tanh(bias))/norm · makeup. The bias gives even harmonics (asymmetry, tube-like).
  - Maths: Pakarinen & Yeh 2009, "A review of digital techniques for modeling vacuum-tube guitar amplifiers", *Computer Music Journal* 33(2), [Scholar](https://scholar.google.com/scholar?q=A+review+of+digital+techniques+for+modeling+vacuum-tube+guitar+amplifiers).
  - ✅
- **Antiderivative anti-aliasing (ADAA) on each stage**: y = (F(u) − F(u₁))/(u − u₁), F = log cosh (the antiderivative of tanh); falls back to tanh of the midpoint when u ≈ u₁. Batched with AVX.
  - Maths:
    - Parker, Zavalishin & Le Bivic 2016, "Reducing the aliasing of nonlinear waveshaping using continuous-time convolution", *DAFx-16*, [Scholar](https://scholar.google.com/scholar?q=Reducing+the+aliasing+of+nonlinear+waveshaping+using+continuous-time+convolution);
    - Bilbao, Esqueda, Parker & Välimäki 2017, "Antiderivative antialiasing for memoryless nonlinearities", *IEEE Signal Processing Letters* 24(7), [Scholar](https://scholar.google.com/scholar?q=Antiderivative+antialiasing+for+memoryless+nonlinearities).
  - ✅ The stage state is reset *at the bias point* (starting from 0 clicked).
- **Fast tanh**: odd Taylor series below 0.3, else 1 − 2/(e^{2|x|} + 1) with a degree-7 polynomial for e^r and the 2ⁿ part built in the float exponent. Max error 1.2e−7 (float precision).
  - Maths: standard range reduction, e.g. Muller, *Elementary Functions: Algorithms and Implementation*, [Scholar](https://scholar.google.com/scholar?q=Elementary+Functions+Algorithms+and+Implementation+Muller).
  - ✅
- **Inter-stage high-pass** (110 Hz; 30 Hz for the bass model): the coupling capacitors between stages.
  - Maths: Pakarinen & Yeh 2009.
  - ✅
- **Bright cap**: a treble shelf that is strongest at low gain and fades as gain rises, like the real treble-bleed across a gain pot.
  - Maths: Yeh 2009 PhD thesis, *Digital implementation of musical distortion circuits by analysis and simulation*, [Stanford](https://ccrma.stanford.edu/~dtyeh/papers/DavidYehThesisdoublesided.pdf).
  - ✅

### 1.4 Tone stack
- **What it does:** bass = low shelf, mid = peak, treble = high shelf, scoop = peak at 650 Hz, cut = shelf. Each one independent (RBJ biquads); bands at exactly 0 dB are skipped (bit-identical).
- **Maths:** RBJ cookbook. The *real* Fender/Marshall/Vox stack is one passive 3rd-order network whose knobs interact: Yeh & Smith 2006, "Discretization of the '59 Fender Bassman tone stack", *DAFx-06*, [DAFx archive](https://dafx.de/paper-archive/details/bbvGpyU59H2nHvV3Iamezg).
- **Verdict:** ✅ correct as an EQ. ⬆ Not the interactive stack (no natural mid-scoop at noon). Upgrade: Yeh & Smith closed form (cheap).

### 1.5 Power amp
- **Clip**: linear up to 0.7, then a tanh shoulder meeting it with slope 1 (continuous value and slope, C¹), approaching ±1. Replaced an old curve that folded back and hard-clamped.
  - Maths: Pakarinen & Yeh 2009.
  - ✅ (C¹ knee + 8× oversampling keeps aliasing low).
- **Sag**: an envelope (fast attack, slow release, rate-scaled) that lowers the gain under load.
  - Maths: Pakarinen & Yeh 2009 (power-supply sag).
  - ✅
- **Cold bias (crossover distortion)**: y·(1 − depth·e^{−50|y|}), a soft dead zone, exactly 0 at 0, continuous. Replaced a version that stepped at every zero crossing (DC and buzz).
  - Maths: crossover distortion as described in Pakarinen & Yeh 2009.
  - ✅
- **Presence / resonance**: high / low shelves scaled by the negative-feedback knob.
  - Maths: RBJ cookbook.
  - ✅ as an approximation. ⬆ The real ones live inside the feedback loop.
- **Tube type / class A**: scale the power drive.
  - ✅ (simple, documented in code)

### 1.6 Cabinet
- **What it does:** high-pass + one speaker resonance peak (60–150 Hz by cab type) + **4th-order Butterworth low-pass** (two biquads, Q 0.5412 and 1.3066) + mic-axis tilt. Room: two short taps (11 / 13 ms). Width: mid/side. When L = R and no room, one chain runs and the other copies its state.
- **Maths:**
  - Butterworth Q values: any filter-design text (e.g. Zölzer, *DAFX*, 2nd ed.);
  - speaker IRs are the industry standard: Gardner 1995, "Efficient convolution without input-output delay", *JAES* 43(3), [Scholar](https://scholar.google.com/scholar?q=Efficient+convolution+without+input-output+delay+Gardner).
- **Verdict:** ✅ correct filters. ⬆ **Biggest realism gap**: a filter model, not an impulse response. Upgrade: partitioned IR convolution with a permissive FFT (pffft, BSD; **not FFTW, which is GPL**).
- **Note:** room and width mix L and R, so the cabinet is order-sensitive next to stereo pedals (measured, `amp_bench commute`).

### 1.7 Output
- **Output volume** (smoothed) → **soft peak limiter** (instant attack, slow release, ceiling 0.95) → clamp ±1.
  - Maths: Giannoulis, Massberg & Reiss 2012 (see comp).
  - ✅ A safety stage, not a tone stage.
- **Master look-ahead limiter** (LEPP host, `Recording/LookaheadLimiter.h`, not part of the amp): 1.5 ms look-ahead, sliding-minimum gain + moving average. Mathematically guaranteed never to pass the ceiling.
  - Now O(1) with a monotonic deque; measured **bit-identical** to the old version (`amp_bench limitsame`).
  - Maths: monotonic-queue sliding minimum, e.g. Lemire 2006, "Streaming maximum-minimum filter using no more than three comparisons per element", [arXiv](https://arxiv.org/abs/cs/0610046).
  - ✅

### 1.8 Chain and switching
- **Slots in any order** (`chain_order`, saved in settings, presets, freeze, export).
- **On/off crossfades**, so switching never clicks.
- **Idle skip** after 8 s of silence.
- **Coefficient-only updates** on knob moves, so tails are kept.
- ✅ Order effects measured on the real chain (`amp_bench chainshuffle`): pure filters and echoes can be reordered among themselves with bit-identical output; drives, moving pedals, dynamics and stereo mixers cannot. See `LEPP_AMP_ROADMAP_FIT_AND_PEDALS.md`, sections 12, 15, 16.

---

## 2. The built-in pedals (in `AmpEffect.cpp`)

**COMP**
- Code: feed-forward, peak detector on |L|+|R|, separate attack/release, gain = (env/thr)^(1/ratio − 1), mix, makeup. The ratio law was fixed: it used to run backwards.
- Maths: Giannoulis, Massberg & Reiss 2012, "Digital dynamic range compressor design: a tutorial and analysis", *JAES* 60(6), [Scholar](https://scholar.google.com/scholar?q=Digital+dynamic+range+compressor+design+a+tutorial+and+analysis).
- Verdict: ✅ law correct. ⬆ Hard knee and linear-domain detector; the paper recommends a soft knee and a log-domain smoothing branch. Note: the default threshold 0.5 barely acts on normal guitar levels.

**WAH**
- Code: RBJ band-pass swept every 32 samples (coefficients only) + 15 % dry, Q-dependent makeup. Modes: LFO (rate ≥ 0.1 Hz) or auto (envelope).
- Maths: RBJ cookbook; a real wah circuit is in Holters & Zölzer 2011, "Physical modelling of a wah-wah effect pedal as a case study for application of the nodal DK method to circuits with variable parts", *DAFx-11*, [Scholar](https://scholar.google.com/scholar?q=Physical+modelling+of+a+wah-wah+effect+pedal+nodal+DK+method).
- Verdict: ✅. ⬆ No parked/expression mode (the "cocked wah"); the response is a band-pass, not the circuit's.

**OD (TS / BB / DS)**
- Code: TS and BB: ADAA tanh soft clip (BB biased), then divided by its quiet-signal gain, so the pedal colours without getting louder. DS: ADAA hard clip.
- Maths: Yeh, Abel & Smith 2007, "Simulation of the diode limiter in guitar distortion circuits by numerical solution of ordinary differential equations", *DAFx-07*, [Scholar](https://scholar.google.com/scholar?q=Simulation+of+the+diode+limiter+in+guitar+distortion+circuits+by+numerical+solution+of+ordinary+differential+equations); ADAA as in 1.3.
- Verdict: ✅

**FUZZ**
- Code: high-pass (BASS) → tanh(tanh(g·x)·k) at 4× oversampling → low-pass / high-pass tilt with a mid dip (the Big-Muff tone circuit).
- Maths: Pakarinen & Yeh 2009; tone-stack style tilt as in Yeh & Smith 2006.
- Verdict: ✅

**OCTAVE**
- Code: sub-octave by a flip-flop on band-limited zero crossings (with hysteresis) × the envelope; octave-up by full-wave rectification (DC removed). 4× oversampling.
- Maths: classic analog octavers (rectifier and divider), described in Zölzer (ed.), *DAFX: Digital Audio Effects*, 2nd ed. (2011), [Scholar](https://scholar.google.com/scholar?q=DAFX+Digital+Audio+Effects+Zolzer).
- Verdict: ✅

**MOD: tremolo**
- Code: 1 − depth·(0.5 − 0.5 sin), divided by its average power so the level holds.
- Maths: Reiss & McPherson 2014.
- Verdict: ✅

**MOD: phaser**
- Code: cascade of 1st-order all-passes, coefficient from a bilinear map, refreshed every 16 samples, feedback.
- Maths: Smith, *Physical Audio Signal Processing* (all-pass phasers), [CCRMA](https://ccrma.stanford.edu/~jos/pasp/).
- Verdict: ✅

**MOD: chorus / flanger / vibrato**
- Code: LFO-modulated fractional delay (linear interpolation), feedback on the flanger only, equal-power dry/wet.
- Maths:
  - Dattorro 1997, "Effect design, Part 2: Delay-line modulation and chorus", *JAES* 45(10), [Scholar](https://scholar.google.com/scholar?q=Effect+design+Part+2+Delay-line+modulation+and+chorus+Dattorro);
  - Laakso et al. 1996, "Splitting the unit delay", *IEEE SPM* 13(1), [Scholar](https://scholar.google.com/scholar?q=Splitting+the+unit+delay+Laakso).
- Verdict: ✅ (linear interpolation = slight treble loss on the wet path; acceptable)

**DELAY**
- Code: fractional read, 50 ms glide on time changes (tape-like, no clicks), low-pass in the feedback, tap tempo.
- Maths: Laakso et al. 1996; Zölzer, *DAFX*.
- Verdict: ✅ Measured: swaps with reverb / volume / acoustic with a bit-identical result (it is linear and time-invariant).

**REVERB**
- Code: Freeverb: 8 parallel damped combs + 4 series all-passes per side (AVX), pre-delay, type sets damping and size, damping corrected for the sample rate.
- Maths:
  - Schroeder 1962, "Natural sounding artificial reverberation", *JAES* 10(3);
  - Moorer 1979, "About this reverberation business", *CMJ* 3(2);
  - review: Välimäki et al. 2012, "Fifty years of artificial reverberation", *IEEE TASLP* 20(5), [Scholar](https://scholar.google.com/scholar?q=Fifty+years+of+artificial+reverberation).
- Verdict: ✅ stable. ⬆ Sounds dated next to a Dattorro plate (Dattorro 1997, "Effect design, Part 1", *JAES* 45(9)) or a feedback delay network (Jot & Chaigne 1991).

---

## 3. The pedals in `AmpPedals.h`

**NOISE GATE**
- Code: peak envelope (2 ms), opens over the threshold, closes 6 dB under it (hysteresis: no chatter), separate attack/release.
- Maths: Reiss & McPherson 2014.
- Verdict: ✅

**CLEAN BOOST / VOLUME**
- Code: smoothed gain (volume with a squared pot taper).
- Verdict: 🔧
  1. The smoothing constant is "0.002 per sample", so the glide is 10 ms at 48 kHz but 2.6 ms at 192 kHz. Make it time-based.
  2. The smoother starts at gain 1, so a short fade-in on start-up (measured). Start at the target.

**TUNER**
- Code: 40 Hz high-pass + 4th-order Butterworth low-pass → decimate to ~24 kHz → YIN cumulative-mean-normalised difference → octave check → parabolic interpolation → a spectral refine of the fundamental's own peak (Goertzel scan + log-parabola). Display path:
  - the first ~65 ms after a pick attack are skipped;
  - a reading needs confidence > 0.75;
  - a new note must be read twice;
  - small moves are smoothed;
  - the last good reading is held for 1.5 s.

  Whammy and Harmony use the raw path.
- Maths:
  - de Cheveigné & Kawahara 2002, "YIN, a fundamental frequency estimator for speech and music", *JASA* 111(4), [Scholar](https://scholar.google.com/scholar?q=YIN+a+fundamental+frequency+estimator+for+speech+and+music);
  - McLeod & Wyvill 2005, "A smarter way to find pitch", *ICMC*, [Scholar](https://scholar.google.com/scholar?q=A+smarter+way+to+find+pitch+McLeod+Wyvill).
- Verdict: ✅ Measured:
  - synthetic (`tunertest`): 288 cases, worst mean error 0.40 cents;
  - real guitars (NSynth, `tuner_nsynth`): 100 % right note on 346 notes from 6 instruments (a 7th instrument's samples are broken: no energy at the labelled pitch);
  - pick-attack error 3.5 cents (was 58);
  - held jitter ~1 cent.

**WHAMMY / HARMONY**
- Code: two-head delay-line pitch shifter with sin² crossfades (equal-gain), window locked to a whole number of the tracked period (no beating).
- Maths: Zölzer, *DAFX* (delay-line pitch shifting); Moulines & Charpentier 1990, "Pitch-synchronous waveform processing techniques for text-to-speech synthesis using diphones", *Speech Communication* 9, [Scholar](https://scholar.google.com/scholar?q=Pitch-synchronous+waveform+processing+techniques+for+text-to-speech+synthesis+using+diphones).
- Verdict: ✅ monophonic by design.

**ENVELOPE FILTER**
- Code: envelope → cutoff; Chamberlin state-variable filter run twice per sample, cutoff capped at 0.2·fs; level-matched.
- Maths: Chamberlin 1985, *Musical Applications of Microprocessors*; Zavalishin, *The Art of VA Filter Design*, [Scholar](https://scholar.google.com/scholar?q=The+Art+of+VA+Filter+Design+Zavalishin).
- Verdict: ✅ safe as capped. ⬆ Could use the TPT `Svf` already in this file.

**UNI-VIBE**
- Code: 4 first-order all-pass stages with staggered sweeps, a lopsided "lamp" LFO, coefficients every 16 samples, stereo.
- Maths: Darabundit, Wedelich & Bischoff 2019, "Digital grey box model of the Uni-Vibe effects pedal", *DAFx-19*, [DAFx archive](https://dafx.de/paper-archive/details/0S-hk54NkQyPwAQyruZITQ).
- Verdict: ✅ plausible. ⬆ The paper's measured lamp/LDR curves would make it exact.

**ROTARY**
- Code: input tube drive (tanh); 800 Hz crossover; horn = modulated delay (Doppler) + amplitude modulation, opposite on L/R; drum = amplitude modulation; separate horn and drum inertia (the drum speeds up 5× slower).
- Maths: Smith, Serafin, Abel & Berners 2002, "Doppler simulation and the Leslie", *DAFx-02*, [Scholar](https://scholar.google.com/scholar?q=Doppler+simulation+and+the+Leslie).
- Verdict: ✅

**RING MOD**
- Code: x·(a + b·sin), divided by its average power.
- Maths: Parker 2011, "A simple digital model of the diode-based ring-modulator", *DAFx-11*, [Scholar](https://scholar.google.com/scholar?q=A+simple+digital+model+of+the+diode-based+ring-modulator); Hoffmann-Burchardi 2008, *DAFx-08*.
- Verdict: ✅ (an ideal multiplier, not a diode ring: a choice)

**BIT CRUSHER**
- Code: round to 2^(bits−1) levels; sample-and-hold at a rate fixed in 44.1 kHz terms.
- Verdict: 🔧 The counter is a signed `int` that only grows: it overflows (undefined behaviour) after ~12 h at 48 kHz. Wrap it.

**TAPE ECHO**
- Code: fractional delay modulated by wow (0.6 Hz) + flutter (7.1 Hz), tanh saturation and low-pass in the feedback, slightly different L/R.
- Maths: Chowdhury 2019, "Real-time physical modelling for analog tape machines", *DAFx-19*, [Scholar](https://scholar.google.com/scholar?q=Real-time+physical+modelling+for+analog+tape+machines).
- Verdict: ✅ ⬆ (no tape hysteresis model; the paper has one)

**SHIMMER**
- Code: 4 delay lines with a normalised Hadamard mix (energy-preserving), damping, and an octave-up pitch shifter in the feedback.
- Maths: Jot & Chaigne 1991, "Digital delay networks for designing artificial reverberators", *AES 90th Conv.*, [Scholar](https://scholar.google.com/scholar?q=Digital+delay+networks+for+designing+artificial+reverberators); Dattorro 1997.
- Verdict: 🔧 The delay network alone is stable (g ≤ 0.97). The extra pitch-shifted feedback path is not proven bounded at decay = 1 and amount = 1. Needs a worst-case test, and a cap if it grows.

**ACOUSTIC SIM**
- Code: 5 cookbook biquads (box high-pass, body resonance, pickup-thickness cut, honk cut, air shelf) + two tiny reflections crossed L/R, fixed level match.
- Maths: Karjalainen, Välimäki, Penttinen & Saastamoinen 1999, "More acoustic sounding timbre from guitar pickups", *DAFx-99*, [Scholar](https://scholar.google.com/scholar?q=More+acoustic+sounding+timbre+from+guitar+pickups); RBJ cookbook.
- Verdict: ✅ Measured: with reflections off it swaps with reverb/delay bit-identically; with them on it mixes L/R (stereo), so it is order-sensitive.

**TALK BOX**
- Code: 3 formant bands (TPT state-variable filters) between the vowels A E I O U, log-frequency glide, picking opens the mouth, level-matched.
- Maths:
  - Peterson & Barney 1952, "Control methods used in a study of the vowels", *JASA* 24(2), [Scholar](https://scholar.google.com/scholar?q=Control+methods+used+in+a+study+of+the+vowels);
  - TPT SVF: Zavalishin.
- Verdict: ✅

**sinh(z)**
- Code: Hilbert pair (Niemitalo's IIR all-pass pair) → z = re + i·im → TAME (|z| squeezed by the [3/2] Padé form of tanh) → |z| capped at 1.5 → drive → truncated odd series of sinh (up to z¹⁵), normalised at |z| = 1 → real part → level-matched. 4× oversampled, SSE. Mode x = the real signal only.
- Maths:
  - one note A·e^{iωt} → only odd harmonics, sizes A^{2k+1}/(2k+1)!;
  - because z has only positive frequencies, chords gain only **sum** tones, never difference tones ("new notes above only");
  - Niemitalo 2003, "90-degree phase difference IIR allpass pair", [note](https://www.mikrocontroller.net/attachment/33904/hilbert_Olli_Niemitalo.pdf);
  - Le Brun 1979, "Digital waveshaping synthesis", *JAES* 27(4), [Scholar](https://scholar.google.com/scholar?q=Digital+waveshaping+synthesis+Le+Brun);
  - Lazzarini & Timoney 2010, "New perspectives on distortion synthesis for virtual analog oscillators", *CMJ* 34(1), [PDF](https://mural.maynoothuniversity.ie/4104/1/VL_New_perspectives.pdf).
- Verdict: ✅ the maths is exact. 🔧 Measured quadrature error:
  - ≤ 0.7° at 44.1/48 kHz down to 41 Hz;
  - ≤ 1.3° at 96 kHz;
  - at 192 kHz: 1.3° at 82 Hz but **18.7° at 41 Hz**.

  Run the pair at half rate at ≥ 176.4 kHz. Also measure aliasing at maximum drive with HARM = 8 (z¹⁵ on high partials at 4×).

**DOPPLER**
- Code: distance → delay d/343 s (fractional read: the pitch swoop comes for free), 1/r loudness with a far fade, distance-dependent air low-pass, constant-power pan; capture or follow, fly-by or hold.
- Maths: Smith et al. 2002 (Doppler via a moving read point); air absorption is a rough curve (exact: ISO 9613-1).
- Verdict: ✅

**Helpers**
- `LevelMatch`: power follower, ±24 dB. ✅
- `OnePole`: matched one-pole. ✅
- `PitchShift`: see Whammy. ✅
- `Bq`: cookbook biquads with double-precision state. ✅
- `Svf`: TPT state-variable filter, unity-peak band-pass. ✅
- `Hilbert`: Niemitalo's coefficients, verified against the note. ✅

---

## 4. Lepp-Eq (`../Eq/`)
- **Code:** 10 RBJ peaking bands with shared Q, optional low-cut / high-cut biquads, output gain, optional hum notches (50/60 Hz and harmonics), an ON switch that crossfades, coefficient-only updates.
- **Maths:** RBJ cookbook; notch filters in Zölzer, *DAFX*.
- **Verdict:** ✅ Measured (`amp_bench eq`):
  - flat = bit-for-bit untouched;
  - the ON fade doesn't click;
  - presets round-trip;
  - all sample rates.

---

## 5. Defects to fix (from this audit, not fixed yet)
1. Boost/volume smoothing is per-sample (rate-dependent) and starts at gain 1.
2. Bit-crusher counter overflow after ~12 h.
3. Shimmer: prove or cap the pitch-shifted feedback loop gain.
4. sinh(z) at ≥ 176.4 kHz: the Hilbert pair below ~50 Hz.
5. Wah: no parked/expression position (feature gap).

## 6. Realism upgrades before selling
1. Cabinet impulse responses (partitioned convolution, pffft).
2. Interactive FMV tone stack (Yeh & Smith 2006).
3. Dattorro plate or FDN reverb.
4. Compressor soft knee and log-domain detector.
