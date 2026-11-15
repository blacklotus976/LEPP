# Lepp-Amp: pedal maths audit, new pedals, the tone fitter, and the sales plan

Status: **organised only, nothing implemented.** Written 2026-11-15.
Companion file: [`LEPP_AMP_DSP_REFERENCES.md`](LEPP_AMP_DSP_REFERENCES.md): the maths and papers of the **current** build, with a verdict per pedal.
Reading order: 0 (decisions) → 3 + 13 (new pedals) → 12, 15, 16 (order) → 4, 10 (the fitter) → 5 (libraries) → 7, 14 (sales).
Sources: the DeepSeek conversation (market, resellers, pedal ideas) + an audit of
`LEPPDLL/src/SoundEffects/GuitarAmp/AmpPedals.h`, `AmpEffect.cpp`, `AmpDsp.h` + papers (listed at the end).

---

## 0. Decisions in one screen

| Topic | Decision |
|---|---|
| Current pedals | Mathematically sound. 4 real defects to fix (section 1.3), 4 realism upgrades worth doing before selling (1.4). |
| sinh(z) | Correct and genuinely distinctive: only *sum* tones, never difference tones (section 2). Two small fixes. |
| New pedals | 15 candidates with maths + papers (section 3). Pick 10. All public-domain maths. |
| Tone fitter | "Overfit on purpose" per user, no trained model. **Measure what can be measured, fit what must be fitted** (section 4). |
| Optimiser | Not 500 steps of plain gradient descent: **Levenberg–Marquardt** (a Gauss-Newton method) on feature residuals. Same "overfit", ~20–40 steps, far more reliable. Adam stays as a fallback. |
| Library | **No libtorch.** Our own templated DSP (`float` normally, `Dual<N>` while fitting) + a ~200-line LM solver. Binary cost ≈ 0 MB. Adept 2 (Apache-2.0) is the backup if reverse mode is ever needed (section 5). |
| Closest prior art | ST-ITO (Steinmetz et al., ISMIR 2024): inference-time optimisation of effect parameters. Our difference: no learned encoder, hand-made deterministic features, our own pedals, runs in a plugin. |
| Sales | €59–79, reseller(s) + own store, 300 × ~€50 is a realistic **ceiling-ish** year-one target, not a floor (section 7). |

---

## 1. Audit of the current pedals

### 1.1 What every pedal does, and the paper behind it

Verdict key: ✅ sound · 🔧 defect to fix · ⬆ upgrade for realism.

| Slot | What the code does | Reference | Verdict |
|---|---|---|---|
| amp: preamp | 1–5 cascaded biased `tanh` stages, 1st-order antiderivative anti-aliasing (ADAA), inter-stage high-pass, **8× oversampled** (min-phase) | Pakarinen & Yeh 2009 (tube amp review); Parker, Zavalishin, Le Bivic 2016 and Bilbao et al. 2017 (ADAA) | ✅ textbook-correct |
| amp: tone stack | bass/mid/treble as **independent** shelves + peak | Yeh & Smith 2006 (real Fender/Marshall/Vox stack is one interacting 3rd-order passive network) | ⬆ the real stack interacts (the famous mid scoop at noon). Replace with the closed-form FMV stack: cheap, and it makes the fitter's job more "amp-like" |
| amp: power amp | linear up to 0.7, then a `tanh` shoulder (slope-continuous), sag envelope, cold-bias crossover dead-zone | Pakarinen & Yeh 2009 | ✅ (C¹ knee + 8× oversampling is fine) |
| amp: presence / resonance | shelves scaled by negative-feedback knob | — | ✅ approximation (real ones sit inside the feedback loop) |
| amp: cabinet | 1 resonance peak + 4th-order Butterworth low-pass + high-pass | Speaker IRs are the industry standard | ⬆ **biggest realism gap.** Add an IR loader with partitioned convolution (Gardner 1995), FFT = pffft (BSD), **not FFTW (GPL)** |
| comp | feed-forward, peak detector, independent attack/release, ratio law fixed | Giannoulis, Massberg & Reiss 2012 | ✅ maths right; ⬆ add a soft knee and log-domain detector (the paper's recommended topology) |
| wah | RBJ band-pass swept every 32 samples + 15 % dry, auto/LFO modes | RBJ cookbook; Holters & Zölzer 2011 (circuit model of a real wah) | ✅ works; optional ⬆ circuit-based response |
| OD (TS / BB / DS) | ADAA `tanh` soft clip with quiet-gain normalisation; ADAA hard clip | Yeh, Abel & Smith 2007 (diode clipper) | ✅ |
| fuzz | `tanh(tanh(g·x)·k)` at 4×, tone = LP/HP tilt with mid dip | Big-Muff tone-stack style | ✅ |
| octave | flip-flop sub-octave (analog OC-2 style), full-wave rectifier octave-up, 4× | classic analog designs | ✅ |
| mod | tremolo (power-normalised), 1st-order all-pass phaser, chorus/flanger/vibrato on a fractional delay | Dattorro 1997 (part 2, delay modulation) | ✅ |
| delay | fractional read, 50 ms glide on time changes, LP in feedback | Laakso et al. 1996 (fractional delay) | ✅ (linear interpolation = slight HF loss on repeats, acceptable, "tape-like") |
| reverb | Freeverb: 8 combs + 4 all-passes per side | Schroeder 1962; Moorer 1979; Välimäki et al. 2012 (review) | ✅ stable; ⬆ sounds dated. Dattorro plate (1997) or a small FDN (Jot & Chaigne 1991) |
| gate (pedal) | peak envelope, 6 dB hysteresis, separate attack/release | Reiss & McPherson 2014 | ✅ |
| clean boost / volume | smoothed gain | — | 🔧 smoothing is "0.002 per sample": 10 ms at 48 kHz but 2.6 ms at 192 kHz. Make it time-based |
| tuner | YIN + spectral refine + attack gate + hold (done this session) | de Cheveigné & Kawahara 2002; McLeod & Wyvill 2005 | ✅ verified on 346 real NSynth guitar notes: 100 % right note |
| whammy / harmony | two-head delay-line pitch shifter, window locked to whole periods | Zölzer (DAFX book); Moulines & Charpentier 1990 (PSOLA) | ✅ monophonic by design |
| envelope filter | Chamberlin SVF run twice per sample, cutoff capped at 0.2 fs | Chamberlin 1985; Zavalishin 2012 | ✅ safe as capped; ⬆ use the TPT `Svf` the talk box already has (cleaner, stable at any cutoff) |
| uni-vibe | 4 all-pass stages, staggered, lamp-shaped LFO | Darabundit, Wedelich & Bischoff 2019 (Uni-Vibe grey-box model) | ✅ plausible; ⬆ the paper's measured LDR curves would make it "the" vibe |
| rotary | horn = modulated delay + AM, drum = AM, 800 Hz crossover, separate horn/drum inertia | Smith, Serafin, Abel & Berners 2002 (Doppler + Leslie) | ✅ |
| ring | `x·(a + b·sin)`, power-normalised | Hoffmann-Burchardi 2008; Parker 2011 (diode ring mod) | ✅ (ideal multiplier, not a diode ring: fine) |
| crush | round to 2^(bits-1) levels, sample-and-hold | — | 🔧 `int count` increments forever: **signed overflow after ~12 h at 48 kHz** (undefined behaviour). Wrap it |
| tape | modulated delay (wow 0.6 Hz + flutter 7.1 Hz), `tanh` in feedback, LP darkening | Chowdhury 2019 (tape physics) | ✅; optional ⬆ hysteresis model |
| shimmer | 4-line FDN, Hadamard mix (energy-preserving), octave-up pitch shifter in the feedback | Jot & Chaigne 1991; Dattorro 1997 | 🔧 **not proven bounded** at decay = 1 and amount = 1: the shifter path adds gain on top of the FDN's 0.97. Needs a worst-case loop-gain test (and a cap if it grows) |
| acoustic | 5 cookbook biquads + 2 tiny body reflections, level-matched | Karjalainen et al. 1999 (electric → acoustic timbre) | ✅ |
| talk box | 3 formant TPT-SVF bands, vowels A-E-I-O-U, log-glide | Peterson & Barney 1952 (formants); Zavalishin 2012 | ✅ |
| sinh(z) | see section 2 | | ✅ + 2 fixes |
| doppler | distance → delay d/c, 1/r loudness, distance-dependent air low-pass, constant-power pan | Smith et al. 2002 | ✅ (air absorption is a rough curve; ISO 9613-1 if ever needed) |

### 1.2 Things already verified by measurement (not just by reading)
- whole amp ≈ 1.5 % of one core at 48 kHz; heaviest pedals add 1–3 %.
- limiter bit-identical after the O(1) rewrite; alias / heap / stress / preset round-trips pass (`amp_bench`).
- tuner on real recorded guitars (`tests/tuner_nsynth.cpp`).

### 1.3 Defects to fix (small)
1. **crush**: signed `int` counter overflow (UB) after ~12 h. Use a wrapping counter.
2. **boost / volume**: per-sample smoothing constant: time differs 4× between 48 and 192 kHz.
3. **shimmer**: prove or cap the loop gain (test: impulse in, decay = 1, amount = 1, shift = +12, run 60 s, peak must not grow).
4. **sinh(z) at 192 kHz**: see 2.3.

### 1.4 Realism upgrades before selling (in order of how much you will hear them)
1. Cabinet IRs (partitioned convolution, pffft). Also lets users load their own IRs: a selling point.
2. Interactive FMV tone stack (Yeh & Smith).
3. Reverb: Dattorro plate.
4. Compressor soft knee.

---

## 2. sinh(z): the deep check

**What it is.** z = x + i·H(x) is the analytic signal (the Hilbert pair). For one note z = A·e^{iωt}:

sinh(z) = Σ z^{2k+1}/(2k+1)! = Σ A^{2k+1} e^{i(2k+1)ωt}/(2k+1)!

Its real part has **only odd harmonics**, sized exactly A^{2k+1}/(2k+1)!. The code's truncated series, normalised so that |z| = 1 maps near full scale, is exactly this.

**Why it is genuinely different (the marketing line, and it is true).** The analytic signal has only positive frequencies. Any power of it, and so any term of the series, contains only **sums** of the input frequencies (2f₁ + f₂ …), **never differences** (f₂ − f₁). A normal distortion makes both, and the differences are the low "mud" and "whale" under chords. sinh(z) only adds notes above. That is the property behind the code comment "new notes mostly above", and it is mathematically exact as long as the Hilbert pair is in quadrature.
Related theory: complex waveshaping / distortion synthesis (Le Brun 1979; Lazzarini & Timoney 2010), and the Bessel-series view of e^{kz} (Lazzarini & Timoney's ModFM).

**Checks done:**
- Hilbert pair (Niemitalo's IIR all-pass pair): coefficients verified against the original note. Measured quadrature error: ≤ 0.7° at 44.1/48 kHz from 41 Hz up; ≤ 1.3° at 96 kHz; **192 kHz: 1.3° at 82 Hz but 18.7° at 41 Hz**.
- TAME uses the [3/2] Padé form of tanh(e)/e: correct.
- |z| is capped at 1.5 before the series: bounded output for any input.
- The series' coefficients 1/((2k)(2k+1)): correct recursion for sinh.

**2.3 Fixes:**
1. At ≥ 176.4 kHz run the Hilbert pair at half rate (decimate by 2, then up), or use a longer all-pass pair designed for that rate, so 7-string / drop-tuned low notes keep the "sum only" property.
2. Aliasing: up to the 15th harmonic of every partial, with 4× oversampling. At high drive the top terms of high partials fold back. Measure alias level at drive = max, harm = 8 with `amp_bench alias`. If audible: 8× for this pedal only, or cap HARM by drive.

**Patent:** none found for complex-analytic waveshaping of audio; the maths is public domain (not legal advice).

---

## 3. New pedal candidates (from DeepSeek + this audit). Pick 10

Effort: S = a day, M = a few days, L = a week+. All are your own C++ from public maths. Freedom-to-operate is generally fine for maths; copying a specific product's algorithm or name is not. Not legal advice.

| # | Pedal | The maths | Paper(s) | Watch out for | Effort |
|---|---|---|---|---|---|
| 1 | **Wavefolder** (Lockhart/Serge style) | fold-back transfer, closed form via Lambert-W, stackable stages | Esqueda, Pöntynen, Parker & Bilbao 2017 | aliasing: they use 1st-order ADAA, we already have ADAA infrastructure | M |
| 2 | **Chebyshev harmonics** | Tₙ(cos θ) = cos nθ: a sine in gives exactly the n-th harmonic; knobs = amount of T₂…T₅ | Le Brun 1979; Arfib 1979 | exact only for a single sine at full scale; on real guitar it's "flavoured", still musical | S |
| 3 | **exp / Bessel shaper (e^{kz})** | complex exponential of the analytic signal = Bessel-I harmonic series (ModFM) | Lazzarini & Timoney 2010 (ModFM, JAES) | normalise by e^{k}; same "sum-only" property as sinh(z): a sibling | S |
| 4 | **Function pedal: f(x) you choose** | e^x, cos(cos x + a·x²) … a curated list of safe formulas | Bilbao et al. 2017 (ADAA for memoryless nonlinearities) | aliasing (numerical ADAA via a precomputed antiderivative table), DC (high-pass after), unbounded functions need a clamp | M |
| 5 | **Complex-plane pack** (z^p, sin z, Möbius (az+b)/(cz+d)) | conformal maps of the analytic signal; Möbius with |c·z|<|d| = a geometric harmonic series | Moorer 1976 (discrete summation formulae) | Möbius pole: must bound |z|; z^p non-integer p has a branch cut (phase jump: a click) | M |
| 6 | **Chaos LFO** (Lorenz / Rössler) | integrate the attractor (RK4 at control rate), map x(t) to filter/pitch/volume | Lorenz 1963; Rössler 1976; Slater 1998 (chaotic sound synthesis) | step size vs rate (keep the integration in time, not samples) | S |
| 7 | **Buffer glitch** (stutter, reverse, tape-stop) | ring buffer + read-head schedules | Collins 2002 (BBCut, algorithmic cutting) | clicks: windowed splices | M |
| 8 | **Granular freeze / scatter** | grains: windowed slices, random position/pitch/density | Roads 2001 (*Microsound*); Truax 1988 | CPU with many grains (cap density) | M |
| 9 | **Spectral freeze / smear** | STFT, hold magnitudes, randomise or advance phases | Dolson 1986; Laroche & Dolson 1999 (phase vocoder) | needs a permissive FFT (pffft); adds one FFT frame of latency | M |
| 10 | **Resonator** (Karplus-Strong / modal bank) | tuned delay + loss filter; modal = bank of 2-pole resonators | Karplus & Strong 1983; Jaffe & Smith 1983 | must stay stable at every tuning (loss < 1) | S |
| 11 | **Bit-flip corruption** | randomly flip chosen bits of the quantised sample | — | trivial; pair with crush | S |
| 12 | **Harmonic tremolo** | split lows/highs, LFO them in opposite phase | (Fender brown-face design) | crossover must sum flat when the LFO is off | S |
| 13 | **Auto-swell** (slow gear) | onset detector → volume ramp per note | Bello et al. 2005 (onset detection tutorial) | false onsets on vibrato | S |
| 14 | **Reverse delay** | read each slice backwards with windows | — | latency = slice length (by design) | S |
| 15 | **Polyphonic drop-tune / capo** | phase-vocoder pitch shift of the whole chord | Laroche & Dolson 1999 | **patent caution**: polyphonic pitch-shifting has commercial patents (e.g. the Whammy/Drop/"POG" families); check freedom-to-operate before shipping | L |

DeepSeek's "Bessel shaper" = #3; its "nested functions" = #4; its "complex power / e^z / sin z / Möbius" = #3 + #5.

**Suggested 10:** 1, 2, 3, 4, 5, 6, 7, 8, 10, 12. Brand them as a family: *"Math pedals"* (1–5), *"Chaos & texture"* (6–8), *"Classic"* (10, 12). Leave 15 out until patents are checked.

---

## 4. The tone fitter ("overfit on purpose")

### 4.1 User flow
1. **Target**: the user loads a WAV/MP3 of the tone they want. The screen asks for a **clean, isolated guitar**: a stem, or separated with a stem separator (e.g. HT-Demucs, MIT licence, run by the user outside LEPP; we don't ship it). Mixed songs work worse: say so in the UI.
2. **Envelope extraction** (the user's own "de-enveloping" pipeline): keep the envelopes, throw the pitches away:
   - *spectral envelope* (timbre, no notes): cepstral smoothing / "true envelope" (Röbel & Rodet 2005);
   - *temporal envelope* (dynamics): short-term level in dB, attack/decay shapes.
3. **The player**: "play a bit": 10–20 s of their clean DI through the plugin's input (a VST3 effect already receives it: no extra recording device needed). Best results if they play **the same riff** as the target (then a stronger, content-matched loss is allowed, 4.3c).
4. **Choose what may move**: all pedals, or a selection (lock the rest). Freeze-locked knobs are excluded.
5. **Fit** (seconds), then **suggest**: the best settings plus 2 alternatives that sound different but score nearly as well, each with a "how close" figure and a one-line explanation ("more bass, less gain, delay 380 ms").

### 4.2 Measure what can be measured, fit what must be fitted
Not everything should go through gradient descent:

| Parameter kind | Method | Why |
|---|---|---|
| EQ, tone stack, cab filters, presence, gain, drive, comp, fuzz, wah position, sinh drive… (continuous, smooth) | **gradient fit** (LM) | smooth effect on the features |
| delay time, delay feedback | **measured**: autocorrelation of the target's temporal envelope | the loss is full of local minima in time; measuring is exact and instant |
| reverb decay | **measured**: Schroeder backward integration (EDR/RT60) on note endings | same |
| tremolo/vibe/chorus rate & depth | **measured**: modulation spectrum of the envelope | same |
| amp model, cab type, stages, OD type, pedal on/off, order | **discrete search**: try the plausible combinations, fit each, keep the best | not differentiable |

### 4.3 The loss (content-independent, because the player's notes differ from the target's)
a. **Spectral envelope distance**: long-term average spectrum on ~40 ERB bands, in log, both sides loudness-normalised.
b. **Dynamics distance**: percentiles (10/50/90/99) of the short-term level in dB, and attack/decay slopes. This captures compression and gain/sag.
c. **Only when the same riff is played**: multi-resolution STFT loss (Yamamoto et al. 2020; auraloss, Steinmetz & Reiss 2020). Beware: spectral losses are bad at pitch (Turian & Henry 2020), another reason pitch is thrown away.
d. **Regulariser**: a small pull towards neutral settings, so among equally good answers the simplest, most musical one wins (and suggestions stay explainable).

### 4.4 The optimiser
The loss is a sum of squared residuals (band differences, percentile differences), which is a nonlinear least-squares problem. The right tool is **Levenberg–Marquardt**:
- uses the Jacobian (one forward-mode pass per chunk of parameters);
- converges in ~20–40 iterations where plain gradient descent needs hundreds and is sensitive to step size;
- still pure "overfit to this target", with no learning and no frozen weights.

Box limits: project onto each knob's range. Robustness: 3–4 starts (neutral + measured guesses + random), keep the best → also yields the "alternatives".
Adam with 500 steps stays available as a fallback (and it is what the DeepSeek text describes).

### 4.5 Speed budget (estimate, to be measured)
- Fit on 1.5 s excerpts at 24 kHz, **no oversampling** during the fit (verify the final answer once at full quality).
- Chain cost ≈ 3 ms per excerpt in `float`; `Dual<8>` ≈ 10× → 30 ms per 8 parameters; 30 free parameters → ~120 ms per LM iteration.
- 30 iterations × 4 starts ≈ **15 s**. Selecting fewer pedals → proportionally faster. Runs on a worker thread, never the audio thread.

### 4.6 Validation (before any marketing claim)
1. **Self-test**: render a DI through random known settings, fit, check the features match (and how far the parameters land: "identifiable" or not).
2. **NSynth / own DI corpus**: fixed suite in `tests/`, like the tuner test.
3. **Small listening test** (MUSHRA-style, ITU-R BS.1534) with 5–10 guitarists: target vs fitted vs a hand-made preset.

### 4.7 Prior art (to know, and to position against)
- DeepAFx-ST (Steinmetz, Bryan & Reiss, JAES 2022): differentiable effects + trained network. *Predicts*: the opposite of our idea.
- **ST-ITO** (Steinmetz et al., ISMIR 2024): optimises effect parameters **at inference time**, with a learned style embedding and the gradient-free CMA-ES. Closest to us. Our differences: no learned encoder (deterministic features), gradient-based LM on our own differentiable pedals, guitar-specific, runs inside a plugin.
- Colonel & Reiss 2021 (reverse-engineering a mix with DDSP); Nercessian 2020 (differentiable parametric EQ matching); Hayes et al. 2024 (DDSP review).
- Commercial "match" tools (EQ matchers such as Spectrum Thief): EQ only. A full pedal-and-amp fitter appears not to exist as a product (DeepSeek's search agrees; not exhaustively verified).

---

## 5. "A mini torch": what to ship instead of libtorch

| Option | Licence | Size | Fit for this job |
|---|---|---|---|
| libtorch (CPU) | BSD | hundreds of MB | ❌ rejected (size) |
| **Own `Dual<N>` + templated DSP + own LM** | ours | ~0 | ✅ **recommended**: differentiates the *same* pedal code we ship (template on the scalar type), no graph, no allocations, exact derivatives, tiny |
| autodiff (autodiff.github.io) | MIT | header-only | ✅ ready-made forward duals if we don't want our own; its reverse mode builds expression trees (too slow for 100k-sample DSP) |
| Adept 2 | Apache-2.0 (was GPL) | small | ✅ backup for reverse mode: fast tape-based AD, 2.7–4× the plain cost (Hogan 2014). Check MSVC build |
| Ceres Solver (Jets + LM) | BSD-3 | a few MB + Eigen (MPL-2) | ✅ if we'd rather not write LM ourselves |
| Enzyme | Apache-2.0 | compiler plugin | ⚠ needs Clang/LLVM, not MSVC: a toolchain change |
| ggml (has autograd + optimisers) | MIT | ~1–2 MB | ⚠ graph-based: recursive per-sample filters don't map well |
| CoDiPack | GPL-3 | — | ❌ GPL |
| CppAD | EPL-2.0 / GPL | — | ⚠ copyleft-ish: avoid for a closed product |

Plan: make the fittable pedals `template<class T>` (float stays the default, so the real-time path is unchanged and benchmarked bit-identical), add `Dual<N>`, a differentiable feature extractor (filterbank + RMS + soft percentiles), and LM with box projection.

---

## 6. VST3 notes (from both conversations)
- VST3 SDK is MIT; AVX is fine inside a plugin: use runtime dispatch, not a global `/arch:AVX2` (see the earlier AVX plan).
- The wrapper adds no latency; process() must not allocate (LEPP's audio path already doesn't).
- The real work is the **embedded GUI** (the screens are now a separate `lepp_fxui.exe`): render into the host's window.
- Report latency (oversampling + limiter) to the host; expose parameters for automation; state = `currentSettings()`.
- Drop FFTW from anything shipped in the plugin (GPL). Cabinet IRs and spectral pedals → pffft.
- Ship first: Lepp-Amp + Lepp-Eq + the fitter (the hook). Validate in Reaper, Cubase, Ableton, FL; pluginval.

---

## 7. Marketing and sales

### 7.1 What the market looks like (DeepSeek's sources; not re-verified unless marked)
- Crowded amp-sim market; free Neural Amp Modeler (NAM) captures are strong; Neural DSP ~€119–169 per suite; indie (GothDSP) €49–69; pedal plugins $39–109.
- Low latency and low CPU are **expected**, not a reason to buy by themselves.
- The fitter is the hook: "drop in a reference, get a starting tone in seconds". It must be fast and believable, or it reads as a gimmick.
- Typical indie first year: tens to low hundreds of copies; good ones reach hundreds to low thousands.

### 7.2 Positioning (one sentence)
*"Lepp-Amp: an amp, an EQ and 30 pedals, including maths pedals that don't exist in hardware, that fits itself to the tone you want, with no AI model inside, under 3 % CPU."*
Proof points: sub-1 ms, CPU numbers, the sinh(z) "only notes above" demo (play a chord: normal distortion vs sinh(z)), and the fitter demo.

### 7.3 Price and channels
- Launch €59–79 (intro discount), later €79.
- **Own store** with a merchant-of-record (Paddle, Lemon Squeezy, FastSpring; Gumroad now acts as one too): they handle EU VAT. Keep 90–95 %.
- **Resellers** (Plugin Boutique, MuseHub, others): a customer-acquisition cost. DeepSeek cites 30 % (exclusive) / 40 % (non-exclusive) for Plugin Boutique (**not verified**: get their vendor terms in writing). MuseHub: 3 M monthly users; it says devs must drive their own traffic. Read every contract for exclusivity before signing (it matters for the open-core plan).
- Put a voucher/registration link in the reseller download, so reseller buyers join **your** email list.

### 7.4 The launch plan (no marketing skills needed, just repetition)
1. **Free capped beta** (50 testers), with a form and testimonials.
2. **Your guitarist friend**: 3–5 short videos.
   - "Drop a reference, get the tone in 10 s"
   - "sinh(z) vs normal distortion on a chord"
   - "30 pedals, <3 % CPU, proof"
   - a weird-sounds video
   Cut each into shorts.
3. **10–20 small YouTubers** (1k–50k subs, amp-sim / experimental guitar): free licence, no review obligation.
4. Communities: KVR, Gearspace, r/guitarpedals, r/audioengineering, NAM/experimental-guitar Discords: show, don't spam.
5. Launch on your store + one reseller the same week; email list from day one.
6. **Open-core later**: free LEPP engine (C++), paid polished VST3. You own the code: allowed, unless a reseller contract says otherwise.

### 7.5 Is 300 × €50 realistic?
Possible, not automatic. It needs the beta, the videos and the creator outreach. A silent release will not get there. Treat 100 as the first milestone, 300 as the year-one goal.

### 7.6 Money and tax (Greece: not advice, ask an accountant)
- Payouts: reseller / merchant-of-record → your bank (Revolut or Eurobank both work; check how each receives business payouts).
- It is **taxable income**. Selling regularly usually means registering a business activity with AADE (έναρξη εργασιών) and paying EFKA contributions. A merchant-of-record handles the customers' VAT; your income tax stays yours.

---

## 8. Open questions for you
1. Which 10 pedals (section 3)?
2. Fit inputs: only "target file + player's DI", or also "same riff" mode?
3. Which parameters may the fitter touch by default: everything, or amp + EQ + drive pedals only (faster, more believable)?
4. Your de-enveloping pipeline: which envelope does it output (spectral, temporal, both), at what frame rate?
5. Cabinet IRs before or after the fitter? (The fitter fits far better with real IRs.)

---

## 9. Update (your answers, 2026-11-15)

- **Every pedal may join the fit, except the tuner**, unless the user removes some.
- **The fitter may also rearrange the pedals.**
- **Freeze captures positions**: already true. `currentSettings()` writes `chain_order`, so presets, freeze, export/import and the autosave all carry the order, and FREEZE also locks it (moves are refused).
- **All 15 new pedals** go in: section 11. Drop-tune stays behind a patent check before release.

---

## 10. The fitter, version 2: all pedals + rearranging, still fast

### 10.1 The problem in numbers
~40 pedals with ~4 knobs each is ~160 continuous knobs, plus on/off per pedal, plus the order (40! orders: impossible to try). A naive fit is hopeless. Three facts make it small:

1. **Most pedals are off for any one target.** A tone uses maybe 4–8 pedals. Find those first, fit only them.
2. **Most orders sound identical.** Two *linear, time-invariant* pedals (EQ, cab, acoustic sim, a static wah) commute: A→B = B→A exactly. Order only matters across *families* that don't commute:
   - **N** nonlinear (OD, fuzz, amp, sinh, fold, crush)
   - **D** dynamics (comp, gate, swell)
   - **F** filters that move (wah, env filter, talk box)
   - **M** modulation (chorus, phaser, vibe, rotary, tremolo)
   - **P** pitch (octave, whammy, harmony, drop)
   - **T** time (delay, tape, reverb, shimmer, reverse, glitch, granular, freeze)
   So the real decisions are a handful of "is X before or after the drive?" questions: comp ↔ drive, wah ↔ fuzz, mod ↔ amp, delay ↔ amp, octave ↔ fuzz, reverb ↔ delay… about **8–12 binary choices**, not 40!.
3. **Time-based settings are measured, not fitted** (section 4.2): delay time, reverb decay and modulation rate come straight from the target's envelope.

### 10.2 The pipeline (each step's time is an estimate for a mid laptop, to measure)

| Step | What happens | Method | Time |
|---|---|---|---|
| 0 | **Read the target**: your de-enveloping pipeline keeps the spectral envelope (timbre) and the temporal envelope (dynamics), throws pitch away | your pipeline + Röbel "true envelope" | < 1 s |
| 1 | **Read the player**: 10–20 s of clean DI through the plugin's own input | — | (playing) |
| 2 | **Measure** delay time (envelope autocorrelation), reverb decay (Schroeder backward integration), modulation rate/depth (envelope modulation spectrum), gate/swell (onset shape) | closed-form estimators | ~0.2 s |
| 3 | **Screen**: which pedals help at all? One gradient of the loss with respect to each pedal's mix/level at its neutral setting, plus a quick "switch on, re-score" for the discrete ones | 1 dual pass + ~40 cheap scores | ~1 s |
| 4 | **Discrete picks** for the screened set: amp model × cab type × OD type. The linear parts (cab, EQ, tone stack) are matched in closed form per combination first, so each combination costs milliseconds | closed-form LTI fit, then rank | ~1–2 s |
| 5 | **Order**: start from the standard chain; try flipping each non-commuting pair among the *active* pedals; each candidate gets a warm-started 5-step LM refit; keep improvements, repeat until none | local search (hill-climb over swaps) | ~2–5 s |
| 6 | **Final fit**: all continuous knobs of the active pedals | Levenberg–Marquardt, 3–4 starts | ~2–4 s |
| 7 | **Verify** at full quality (8× oversampling on), produce best + 2 alternatives + explanations | 1 render | ~0.3 s |

**Total ≈ 6–12 s**, on a worker thread (never the audio thread). While it runs, the mini-screen shows the knobs moving live: a free demo video.

### 10.3 How lightweight
- **Code:** our own `Dual<N>` + a ~200-line LM + feature extractor ≈ a few hundred KB of binary. No libtorch, nothing to download.
- **Memory while fitting:** excerpts of 1.5 s at 24 kHz (36k samples) × a few `Dual<8>` buffers ≈ **2–5 MB**. Released afterwards.
- **Audio path:** unchanged. The pedals become `template<class T>`; the real-time build still uses `float`, and the benchmarks must stay bit-identical before this is merged.
- **Determinism:** fixed random seeds for the multi-starts, so the same inputs always give the same answer (a selling point: "not a black box, not random").

### 10.4 What "optimal" honestly means
It finds the **best match it can reach from these features**, not a proven global optimum: the order search is local and the loss is non-convex. In practice: multi-start + measured initial guesses + the swap search make it reliable. The self-test (section 4.6, random known settings → refit) is how we prove it before claiming it.

---

## 11. The 15 new pedals: what they sound like, what they do, the maths, the papers

For each: **Sound** (what a player hears), **Does** (what it is), **Maths**, **Knobs**, **Papers**, **Why it sells**.

### 11.1 Wavefolder ("FOLD")
- **Sound:** not "more distortion" but *glassy, metallic, vocal* overtones that move as you pick harder. Soft playing is almost clean, hard playing blooms into a bright, ringing, synth-like tone. Think West-coast synth on a guitar.
- **Does:** when the wave goes over a threshold, instead of being cut flat (clipping) it is *folded back* down; with more drive it folds several times.
- **Maths:** Lockhart folder: closed form with the Lambert-W function; Serge: chained folding stages; first-order ADAA against aliasing.
- **Knobs:** FOLD (drive), SYMMETRY (bias: even harmonics), STAGES, MIX.
- **Papers:** Esqueda, Pöntynen, Parker & Bilbao 2017; Bilbao et al. 2017 (ADAA).
- **Why it sells:** no common guitar pedal does this; extremely demo-able.

### 11.2 Chebyshev harmonics ("HARMONIC")
- **Sound:** precise colour: add a touch of 2nd harmonic for "tube warmth", 3rd for "hollow/clarinet", 5th for "nasal/brassy", without the grit of a drive.
- **Does:** a waveshaper built from Chebyshev polynomials, where each knob adds one specific harmonic.
- **Maths:** Tₙ(cos θ) = cos(nθ). A full-scale sine through Σ aₙTₙ gives exactly harmonics with amplitudes aₙ. On real guitar input it's "flavoured" rather than exact. Pre-normalise the input level; ADAA or 4× OS.
- **Knobs:** H2, H3, H4, H5, LEVEL.
- **Papers:** Le Brun 1979; Arfib 1979.
- **Why it sells:** "harmonic EQ": a tone-shaping tool producers understand instantly.

### 11.3 e^z / Bessel shaper ("EXP-Z"), sinh(z)'s sibling
- **Sound:** like sinh(z): new notes only *above* what you play, chords stay clean underneath. But with *both* odd and even harmonics, so it is warmer, rounder and fuller than sinh(z)'s odd-only bite. At high drive it turns organ-like and bell-like.
- **Does:** the guitar as a spinning complex number z (the analytic signal, shared with sinh(z)), passed through e^{k·z}.
- **Maths:** e^{k·A e^{iωt}} = Σ (kA)ⁿ e^{inωt}/n!: all harmonics, sizes kⁿ/n!. Equivalent to ModFM's Bessel series. Normalise by e^{k}; bound |z|.
- **Knobs:** DRIVE (k), HARM (terms), TAME, MIX.
- **Papers:** Lazzarini & Timoney 2010 (ModFM, JAES; distortion synthesis, CMJ).
- **Why it sells:** a family. "sinh(z) for bite, e^z for warmth" is a story.

### 11.4 Function pedal ("f(x)")
- **Sound:** whatever the formula makes. Curated recipes:
  - `e^x`: one-sided, fuzzy, gated-sounding
  - `cos(cos x + a·x²)`: shimmering, unstable, ring-mod-like
  - `x·e^{−x²}`: fold-back softness
  - `tanh(x)·cos(bx)`: growl
  - `atan`: the classic soft clip
- **Does:** runs the signal through a chosen formula; knobs control its parameters.
- **Maths:** memoryless waveshaping. Each formula gets a precomputed antiderivative table, so first-order ADAA works for any f. High-pass after it (one-sided functions make DC); level-match; clamp unbounded functions.
- **Knobs:** FORMULA (list), A, B, DRIVE, MIX.
- **Papers:** Bilbao et al. 2017 (ADAA for any memoryless nonlinearity); Parker, Zavalishin & Le Bivic 2016.
- **Why it sells:** "the maths pedal": your brand in one pedal. Later: user-typed formulas (with a safety check).

### 11.5 Complex-plane pack ("Z-PLANE": z^p, sin z, Möbius)
- **Sound:**
  - **z²:** an octave up, perfectly clean (the analytic signal squared doubles every frequency). An octave-up *without* the octave-fuzz grit.
  - **z^p, non-integer p:** "in-between" pitches, inharmonic and bell-like.
  - **sin z:** like sinh(z) with alternating-sign terms; more hollow, vocal.
  - **Möbius (az+b)/(cz+d):** a smooth geometric series of harmonics ("buzz" without clipping); near its pole it screams.
- **Does:** maps the complex signal through a conformal map; outputs the real part.
- **Maths:** z^p = |z|^p e^{ipθ}, with a branch cut at θ = ±π handled by phase-unwrapping across samples, else it clicks. The Möbius map 1/(1 − r·e^{iθ}) = Σ rⁿe^{inθ} is Moorer's discrete summation formula; keep |c·z| < |d|.
- **Knobs:** SHAPE (z^p / sin z / Möbius), PARAM (p or r), DRIVE, MIX.
- **Papers:** Moorer 1976; Lazzarini & Timoney 2010.
- **Why it sells:** "pedals that only exist in maths": no hardware can do this.

### 11.6 Chaos LFO ("LORENZ")
- **Sound:** modulation that *breathes* and never repeats: a filter, vibrato or tremolo that drifts like a living thing. Slow is organic tape-like wobble; fast is nervous, fluttering motion.
- **Does:** instead of a sine LFO, the Lorenz (or Rössler) system is integrated in real time; one coordinate drives the chosen target.
- **Maths:** dx/dt = σ(y−x), dy/dt = x(ρ−z)−y, dz/dt = xy−βz. Integrated with RK4 at control rate; the speed scales time; ρ sets how chaotic it is.
- **Knobs:** TARGET (filter / pitch / volume / pan), SPEED, CHAOS (ρ), DEPTH.
- **Papers:** Lorenz 1963; Rössler 1976; Slater 1998.
- **Why it sells:** "never the same twice" is a strong ambient/experimental pitch.

### 11.7 Buffer glitch ("GLITCH": stutter, reverse, tape-stop)
- **Sound:** the stuttering, chopped, repeating fragments of electronic music and IDM. A note becomes a machine-gun repeat, flips backwards, or slows to a halt like a tape machine losing power.
- **Does:** records into a ring buffer and plays slices back on rhythmic or random schedules.
- **Maths:** read-head scheduling, windowed splices (no clicks); tape-stop = read speed ramping to 0 (pitch falls with it).
- **Knobs:** MODE, SIZE (slice length / tempo division), CHANCE, MIX. Syncs to the host tempo in the VST3.
- **Papers:** Collins 2002 (BBCut, algorithmic break-beat cutting).
- **Why it sells:** proven pedal category (glitch boxes sell well); great short-form video material.

### 11.8 Granular freeze / scatter ("GRAIN")
- **Sound:** turns playing into clouds: shimmering pads, scattered droplets, frozen chords that hang and sparkle, or a smeared wash with pitch jumps inside it.
- **Does:** cuts the recent audio into tiny windowed "grains" (10–200 ms) and replays many of them with random position, pitch and timing.
- **Maths:** grain = slice × Hann window; density, size, pitch-spread, position-spread; freeze = stop writing the buffer.
- **Knobs:** SIZE, DENSITY, SPREAD (pitch/position), FREEZE, MIX.
- **Papers:** Roads 2001 (*Microsound*); Truax 1988.
- **Why it sells:** ambient/post-rock players pay for this alone.

### 11.9 Spectral freeze / smear ("SPECTRA")
- **Sound:** freeze one moment of a chord into an *endless, perfectly still pad*, or smear the sound into a glassy, wind-like shimmer. Different from granular: no grain texture, totally smooth.
- **Does:** short-time Fourier transform: keep each frequency's strength, invent fresh phases, rebuild (overlap-add).
- **Maths:** phase vocoder; freeze = hold magnitudes, advance phases at bin frequency + small randomness; smear = average magnitudes over time.
- **Knobs:** FREEZE (footswitch), SMEAR, BLUR (randomness), MIX.
- **Papers:** Dolson 1986; Laroche & Dolson 1999.
- **Latency:** one FFT frame (~20–40 ms) by nature; report it to the host.
- **Licence:** needs pffft (BSD), not FFTW.
- **Why it sells:** the "infinite sustain pad" demo stops people scrolling.

### 11.10 Resonator ("STRING": Karplus-Strong / modal)
- **Sound:** your guitar excites a *virtual instrument*: a sitar-like drone string, ringing metal tines, a tuned bell, or a hollow tube that sings along with each note.
- **Does:** feeds the guitar into tuned delay lines (strings) or a bank of resonant filters (bells/bars) that ring at chosen pitches.
- **Maths:** Karplus-Strong: delay of length fs/f₀ with a loss/low-pass filter in the loop, fractional-delay tuning. Modal: a bank of 2-pole resonators at inharmonic ratios (bar 1 : 2.76 : 5.40…). Loss < 1 always, so it stays stable.
- **Knobs:** PITCH (or "follow key"), DECAY, MATERIAL (string ↔ metal ↔ glass), MIX.
- **Papers:** Karplus & Strong 1983; Jaffe & Smith 1983.
- **Why it sells:** "sitar / bell guitar" with one pedal.

### 11.11 Bit-flip corruption ("CORRUPT")
- **Sound:** digital failure: crackles, sudden harsh bursts, broken-modem noise, controlled by how often bits are flipped. From subtle "old sampler grit" to total destruction.
- **Does:** quantises the sample and randomly flips chosen bits (low bits = noise; high bits = violent jumps).
- **Maths:** integer quantisation + a Bernoulli bit mask (probability per sample); optional envelope-follow (only corrupts loud parts).
- **Knobs:** BITS, CHANCE, WHICH (low ↔ high bits), MIX.
- **Papers:** none needed (basic quantisation); pairs with CRUSH.
- **Why it sells:** cheap to build, a niche that loves it (lo-fi, noise, glitch).

### 11.12 Harmonic tremolo ("HARM-TREM")
- **Sound:** the famous 1960s Fender "brownface" throb: a softer, swirling, almost phaser-like pulse, more liquid than a normal volume tremolo, because lows and highs pulse in opposite phase.
- **Does:** splits the signal into low and high bands; one band's volume goes up while the other's goes down.
- **Maths:** complementary crossover (must sum flat when the LFO stops) + two anti-phase gains + optional LFO shape (sine ↔ "lamp").
- **Knobs:** RATE, DEPTH, CROSSOVER, SHAPE.
- **Papers:** circuit lore; crossover maths in Zölzer (DAFX).
- **Why it sells:** a classic every guitarist knows by name.

### 11.13 Auto-swell ("SWELL", slow gear)
- **Sound:** removes the pick attack and fades every note in, like a violin or a pedal-steel volume swell, without touching a volume pedal.
- **Does:** detects each new note (onset) and ramps the volume from 0 to full over the chosen time.
- **Maths:** onset detection (spectral flux / envelope slope with a threshold and re-arm time), then a gain ramp (linear or logarithmic).
- **Knobs:** SENSITIVITY, RISE TIME, CURVE.
- **Papers:** Bello et al. 2005 (onset detection tutorial).
- **Why it sells:** ambient players' staple; pairs with GRAIN and SPECTRA ("ambient kit").

### 11.14 Reverse delay ("REVERSE")
- **Sound:** every phrase comes back *backwards*, swelling in toward the note: the psychedelic "Are You Experienced" backwards-guitar sound, played live.
- **Does:** records slices and plays each one reversed, crossfaded, mixed under the dry guitar.
- **Maths:** double-buffered slices, reversed read with Hann crossfades; slice length = delay time (host-tempo sync); optional feedback.
- **Knobs:** TIME, FEEDBACK, MIX.
- **Papers:** standard delay-line techniques (Zölzer, DAFX).
- **Why it sells:** instantly recognisable; easy demo.

### 11.15 Polyphonic drop-tune / capo ("DROP")
- **Sound:** your whole guitar, chords included, tuned down (drop D, a full step, an octave) or up like a capo, without retuning; at ±12 it's a clean octave pedal for chords.
- **Does:** shifts all pitches of everything played by a fixed interval.
- **Maths:** phase vocoder pitch shift with phase locking (Laroche & Dolson 1999) and transient handling; latency ~10–25 ms.
- **Knobs:** SEMITONES (−12…+12), DRY/WET, TIGHT (transients).
- **Papers:** Laroche & Dolson 1999.
- **⚠ Patent check before release:** commercial polyphonic pitch shifting is a patented area. The method here is the published academic one, but get a freedom-to-operate check.
- **Why it sells:** practical everyday tool, appeals beyond the "weird" crowd.

### 11.16 Pricing story with all of them
26 existing + 15 new = **41 pedal slots + amp + EQ + tuner + the fitter**. Packaged as kits:
- **Classic:** drive, mod, delay, reverb, harmonic tremolo, swell, reverse, drop.
- **Math pedals:** sinh(z), e^z, fold, Chebyshev, f(x), Z-plane.
- **Texture & chaos:** grain, spectra, glitch, Lorenz, corrupt, resonator.
- **Fitter:** "drop in a tone, it builds the board".

At €69–79 that compares with Neural DSP €119–169 for one amp suite, pedal plugins at $39–109 *each*, and glitch/granular plugins usually sold separately.
- **Price argument:** "a whole pedalboard, including pedals that can't exist in hardware, for the price of one pedal plugin".
- **Credibility argument:** every pedal cites its published maths. Put this table (simplified) on the product page.

---

## 12. Order search: only reorder what actually changes the sound

### 12.1 The rule
Swapping two neighbouring pedals A→B into B→A changes nothing when they **commute**. Maths:
- **Exactly commute:** two *linear, time-invariant* (LTI) pedals. Each is a convolution with an impulse response, and convolution is commutative: h₁ * h₂ = h₂ * h₁. So EQ, cab, acoustic sim, a fixed wah, delay (with a fixed time) and reverb can be in any order among themselves. **Delay→reverb sounds exactly like reverb→delay.**
- **A pedal that is off** is the identity: it commutes with everything, so it leaves the search entirely.
- **A plain gain** (volume) commutes with every *linear* pedal, but not with a drive (it changes how hard the drive is hit).
- **Nearly commute:** a *slowly moving* linear pedal (tremolo, chorus, phaser) next to a *short* LTI filter (EQ, cab). The movement hardly changes during the filter's few milliseconds of memory. Not exact, but inaudible.
- **Never commute:** anything nonlinear (drives, sinh, fold, crush), pitch shifters, dynamics (comp, gate, swell) and anything with long time-varying memory (glitch, grain, reverse).

On top of the rules, LEPP **measures** it at fit time: for each pair of neighbouring active pedals, render A→B and B→A on 0.5 s of the player's DI at the current settings and compare the features. If the difference is below hearing, they count as commuting this time. (An OD at very low gain is nearly linear and then commutes too.) Cost: a few ms per pair.

### 12.2 Classes used for the rules
| Class | Meaning | Pedals |
|---|---|---|
| **L** linear, fixed | a filter or echo whose settings don't move | EQ (Lepp-Eq), cab, tone stack, acoustic, volume, clean boost*, fixed-position wah, delay, reverb, STRING (fixed pitch) |
| **M** linear, moving | same maths each sample but a knob moves by itself | tremolo, chorus, flanger, phaser, vibe, ring, doppler, harmonic tremolo, LORENZ, REVERSE, GLITCH, GRAIN |
| **N** nonlinear | the output is a curve of the input | amp, OD, fuzz, crush, sinh(z), tape (tanh in its feedback), rotary (its drive), FOLD, HARMONIC, EXP-Z, f(x), Z-PLANE, CORRUPT, SPECTRA |
| **D** dynamics | the gain depends on how loud you play | comp, gate, auto-wah, envelope filter, talk box, SWELL |
| **P** pitch | moves notes | octave, whammy, harmony, shimmer, DROP |

*Boost is linear but it sets how hard the next drive is hit, so it never commutes with an N after it.

### 12.3 What it saves (computed by brute force, `scratchpad` script)
Example: 8 pedals on: EQ, cab, delay, reverb, OD, amp, chorus, comp.

| Method | Orders to consider |
|---|---|
| every order | 8! = **40,320** |
| merge exact swaps (L with L) | **15,000** |
| + near swaps (moving next to short filter) | **10,080** |
| **two-level gap search (below)** | **≤ 120 short refits per pass** |

(Mathematically, "orders up to swapping commuting neighbours" are *traces* of a partially commutative monoid; the Cartier–Foata normal form picks one representative per class. That's how the counts above were computed.)

### 12.4 The two-level gap search ("order a few, then all")
1. **Core first.** Take only the pedals that never commute: N, D, P (in the example: OD, amp, comp, so 3 pedals). Try their orders: 3! = 6. Start with the musically usual one (gate → comp → drives → amp), and keep the best.
2. **Then everyone else, by gap, not by exact place.** The core leaves gaps: before the comp, between comp and OD, between OD and amp, after the amp (4 gaps). Each L or M pedal only chooses **which gap** it sits in. Inside a gap its exact place doesn't matter (12.1). One pass = each of the 5 others tries each of the 4 gaps: 20 short warm-started refits.
3. **Repeat** step 2 until no move helps (usually 1–2 passes), then re-check the core order once.
4. With more core pedals, the core step uses the same swap-and-keep search instead of trying all orders.

Worst case for the example: 6 core orders × 20 moves = 120 refits of ~5 LM steps on a 0.5–1.5 s excerpt: a few seconds. Typical: far fewer, because most core orders are rejected after one score.

---

## 13. The suggested pedals, analytically

Notation: x(t) is the guitar. A single note is a sum of partials Σ aₖ cos(kωt). z(t) = x + i·H{x} is the *analytic signal* (x plus its 90°-shifted copy from the Hilbert pair): one note = A·e^{iωt}, a point turning around a circle.

Each entry: **Formula** · **What one note becomes** · **What a chord becomes** · **Sounds like** · **Class** (section 12) · **Knobs** · **Paper**.

**1. FOLD (wavefolder)**
- Formula: y = folder(g·x + b). Past a threshold the wave turns back down, repeatedly as g grows. Lockhart form via the Lambert-W function.
- One note: harmonics that *move around* as you pick harder. Some get louder, some vanish and come back (the "sweeping" quality).
- Chord: dense intermodulation; best on single notes or power chords.
- Sounds like: West-coast synth, glassy, metallic, vocal.
- Class N. Knobs: FOLD (g), SYMMETRY (b), STAGES, MIX.
- Paper: Esqueda, Pöntynen, Parker & Bilbao 2017 (+ 1st-order ADAA).

**2. HARMONIC (Chebyshev)**
- Formula: y = Σₙ cₙ·Tₙ(x/A), where Tₙ(cos θ) = cos nθ.
- One note at level A: exactly cₙ of the n-th harmonic, nothing else. At other levels: close, slightly different.
- Chord: like any polynomial, adds sum *and* difference tones (keep cₙ small on chords).
- Sounds like: warmth (2nd), hollow (3rd), bright edge (4th), nasal/brass (5th). A "harmonic EQ".
- Class N. Knobs: H2, H3, H4, H5, LEVEL. An input level follower keeps A ≈ the playing level.
- Paper: Le Brun 1979; Arfib 1979.

**3. EXP-Z (e^z / Bessel)**
- Formula: y = Re{e^{k·z}} / e^{k}.
- One note: e^{kA e^{iωt}} = Σ (kA)ⁿ e^{inωt}/n!, so *every* harmonic, sizes (kA)ⁿ/n!.
- Chord: only **sum** tones (f₁+f₂, 2f₁+f₂…), never differences, because z has only positive frequencies. No mud under chords.
- Sounds like: warm, round, organ/bell at high k. sinh(z)'s even-harmonic sibling.
- Class N. Knobs: DRIVE (k), HARM (terms), TAME, MIX.
- Paper: Lazzarini & Timoney 2010 (ModFM, Bessel series).

**4. f(x) (function pedal)**
- Formula: y = f(g·x) from a curated list, then DC-removed and level-matched.
- One note:
  - odd f (atan, x·e^{−x²}) → odd harmonics only;
  - one-sided f (eˣ) → even and odd, plus DC (removed);
  - cos(cos x + a·x²) → a Bessel-like spread of harmonics that changes with level (shimmery).
- Chord: sums and differences (like any real waveshaper).
- Sounds like: anything from soft clip to growl to unstable shimmer, depending on f.
- Class N. Knobs: FORMULA, A, B, DRIVE, MIX.
- Paper: Bilbao et al. 2017 (ADAA for any memoryless f, via a precomputed antiderivative table).

**5. Z-PLANE (z^p, sin z, Möbius)**
- Formulas: y = Re{(z/|z|max)^p}, Re{sin(g·z)}, Re{(a·z+b)/(c·z+d)}.
- One note:
  - z² → exactly 2ω: a clean octave up;
  - z^p → frequency p·ω: a non-harmonic, bell-like pitch;
  - sin z → odd harmonics with alternating signs;
  - Möbius 1/(1−r·z) → harmonics falling as rⁿ, a smooth buzz.
- Chord: sum tones only (same reason as EXP-Z). z² of a chord = every note an octave up, plus their sums.
- Sounds like: octave-up without fuzz grit; bells; vocal hollow; smooth synth buzz.
- Class N (z² behaves like P). Knobs: SHAPE, PARAM (p or r), DRIVE, MIX. Bound |r·z| < 1 for Möbius; unwrap the phase for z^p.
- Paper: Moorer 1976 (discrete summation formulae); Lazzarini & Timoney 2010.

**6. LORENZ (chaos LFO)**
- Formula: integrate dx/dt = σ(y−x), dy/dt = x(ρ−z)−y, dz/dt = xy−βz (RK4, control rate); m(t) = normalised x(t) drives a target (gain, filter cutoff, delay time, pan).
- One note: the note's level, brightness or pitch wanders without ever repeating.
- Chord: same, whole chord together.
- Sounds like: breathing, organic wobble; fast = nervous flutter.
- Class M. Knobs: TARGET, SPEED, CHAOS (ρ), DEPTH.
- Paper: Lorenz 1963; Rössler 1976; Slater 1998.

**7. GLITCH (stutter / reverse / tape-stop)**
- Formula: y(t) = x(t − τ(t)), where τ(t) is a schedule (repeat a slice; read it backwards; slow the read speed to 0).
- One note: chopped into rhythmic repeats; reversed slices swell in; tape-stop drops the pitch to nothing.
- Chord: same, it moves time, not pitch.
- Sounds like: IDM / electronic stutter, tape machine dying.
- Class M (linear in x, long time-varying memory). Knobs: MODE, SIZE (tempo-synced), CHANCE, MIX.
- Paper: Collins 2002 (BBCut).

**8. GRAIN (granular)**
- Formula: y = Σ_g w(t−t_g)·x(s_g + r_g(t−t_g)): many short windowed grains, each from position s_g, played at rate r_g.
- One note: a cloud of tiny copies, spread in time and (if r_g ≠ 1) pitch.
- Chord: a shimmering pad; freeze = stop recording, the cloud hangs.
- Sounds like: ambient pads, sparkle, frozen chords.
- Class M. Knobs: SIZE, DENSITY, SPREAD, FREEZE, MIX.
- Paper: Roads 2001; Truax 1988.

**9. SPECTRA (spectral freeze / smear)**
- Formula: STFT X(m,k) = |X|e^{iφ}; freeze: keep |X(m₀,k)| and advance φ by each bin's frequency (+ jitter); smear: average |X| over time; then inverse STFT, overlap-add.
- One note: frozen, it rings forever with no decay and no pick; smeared, it blurs into the next.
- Chord: a perfectly still pad (no grain texture, unlike GRAIN).
- Sounds like: infinite sustain, glassy wind, "e-bow pad".
- Class N (magnitudes are modified). Knobs: FREEZE, SMEAR, BLUR, MIX. Latency: one frame (20–40 ms). FFT: pffft.
- Paper: Dolson 1986; Laroche & Dolson 1999.

**10. STRING (resonator)**
- Formula: Karplus-Strong y[n] = x[n] + g·LP(y[n−N]), N = fs/f₀; modal: y = Σⱼ resonator(x; fⱼ, decayⱼ).
- One note: excites strings/bars tuned to f₀ (and its ratios). Notes that match ring loudly (sympathetic resonance); others only colour.
- Chord: rich drone if the resonator is tuned to the key.
- Sounds like: sitar/tanpura drone, kalimba/metal tines, bells, hollow tube.
- Class L at a fixed pitch (an LTI filter: commutes with EQ/cab/delay); M if it follows the key. Knobs: PITCH, DECAY (g), MATERIAL (string ↔ bar ratios, damping), MIX.
- Paper: Karplus & Strong 1983; Jaffe & Smith 1983.

**11. CORRUPT (bit-flip)**
- Formula: q = round(x·2^{b−1}); flip bit j with probability p per sample; y = q'/2^{b−1}.
- One note: low bits → hiss/crackle; high bits → sudden loud spikes (each flip of bit j is a jump of 2^{j−b+1}).
- Chord: same, it doesn't care about pitch.
- Sounds like: broken sampler, modem noise, controlled digital destruction.
- Class N. Knobs: BITS, CHANCE (p), WHICH (j range), MIX (+ "only when loud").
- Paper: basic quantisation (no paper needed).

**12. HARM-TREM (harmonic tremolo)**
- Formula: y = (1 + d·m(t))·LP(x) + (1 − d·m(t))·HP(x), with LP + HP = x (complementary crossover).
- One note: lows and highs pulse in turn. Total level nearly constant, the *tone* swings (that's why it sounds phaser-like).
- Chord: same.
- Sounds like: the 1960s Fender brownface swirl.
- Class M. Knobs: RATE, DEPTH (d), CROSSOVER, SHAPE.
- Paper: crossover maths (Zölzer, DAFX).

**13. SWELL (auto-swell / slow gear)**
- Formula: onset detector o[n] (envelope slope or spectral flux > threshold) restarts a ramp g(t) = min(1, (t − t_onset)/T); y = g·x.
- One note: no pick attack; fades in over T.
- Chord: the strum fades in as one.
- Sounds like: violin, pedal-steel volume swells.
- Class D. Knobs: SENSITIVITY, RISE (T), CURVE.
- Paper: Bello et al. 2005.

**14. REVERSE (reverse delay)**
- Formula: in slices of length L, y(t) = x(t_slice_end − (t − t_slice_start)), Hann-crossfaded, + feedback.
- One note: comes back backwards, swelling *toward* the attack.
- Chord: same.
- Sounds like: backwards-tape psychedelia, live.
- Class M. Knobs: TIME (L, tempo-synced), FEEDBACK, MIX.
- Paper: delay-line techniques (Zölzer, DAFX).

**15. DROP (polyphonic pitch shift)**
- Formula: phase vocoder with phase locking: every partial at f → f·2^{s/12}, the spectral envelope optionally kept.
- One note: moved by s semitones, same timbre.
- Chord: the whole chord moved (unlike WHAMMY, which tracks one note).
- Sounds like: drop-D/capo without retuning; ±12 = clean octave for chords.
- Class P. Knobs: SEMITONES, MIX, TIGHT. Latency 10–25 ms.
- Paper: Laroche & Dolson 1999. ⚠ Patent check before release.

---

## 14. Sample rates, memory, latency, more pedals, the 300-in-3-months plan

### 14.1 Sample rates (clean at every rate)
Rule: every time constant in **seconds**, every frequency in **Hz**, converted with the current rate at init/knob change. Never a fixed "per sample" constant.
Known exceptions to fix:
- boost/volume smoothing (0.002 per sample);
- Hilbert pair at ≥ 176.4 kHz below ~50 Hz;
- crush's overflowing counter.

The nonlinear core picks its oversampling by rate (8× under 88.2k, 4× under 176.4k, 2× above), so every rate runs the shapers at ~350–400 kHz.

### 14.2 Memory (measured from the buffer sizes in the code)
Today every pedal's buffer is allocated at init, used or not: ≈ 11.7 s of audio = **2.2 MB @48k, 4.5 MB @96k, 9 MB @192k**.
Plan for 40+ pedals:
- allocate a pedal's buffers **when it is switched on**, on the UI thread, then hand them to the audio thread with a pointer swap; free them when it has been off for a while;
- one shared "time arena" for the long buffers (delay, tape, glitch, grain, reverse, looper);
- cap: glitch 2 s, grain 4 s, reverse 2 × 2 s, looper by the user's choice.

Typical board in use: < 5 MB at 48 kHz.

### 14.3 Latency (the biggest selling point)
- Amp core: ~0.2 ms (minimum-phase oversampling, measured 9 samples at 48k).
- All current pedals: zero added latency.
- LEPP's own master limiter (1.5 ms) is a host thing; inside a DAW the plugin doesn't need it.
- New pedals that need a window (SPECTRA, DROP): 10–40 ms by nature. Mark them with a "latency" badge and report it to the DAW, so everything else stays ~0.2 ms.

### 14.4 More pedals (Claude's suggestions)
| Pedal | What it is | Why it sells |
|---|---|---|
| **12-STRING** | clean octave-up via z² (analytic signal) + slightly detuned, slightly delayed unison | every guitarist wants a 12-string; ours has no octave-fuzz grit |
| **MANDELBROT** | iterate z ← z² + c on the analytic signal 1–3 times, bounded, DC removed | sum-tones only, chaotic only where c says so; "the Mandelbrot pedal" is a headline |
| **FREQ SHIFT** (Bode) | shift every frequency by the same Hz with the existing Hilbert pair | inharmonic metal/robot, barber-pole effects; almost free to build |
| **BARBER-POLE** (Shepard) | phaser/flanger that seems to rise forever | ear-candy demo (Shepard 1964) |
| **DOUBLER** (ADT) | two short modulated delays + slight pitch drift, panned | studio "double-tracked" guitar from one take |
| **FEEDBACK** (sustainer) | tracks the held note, blooms a chosen harmonic like amp feedback | rock players love it; our low latency makes it feel real |
| **SUB SYNTH** | octave flip-flop square → resonant filter, zero latency | bass-synth guitar, 80s/synthwave |
| **PICKUP** | moves the virtual pickup: the string's comb filter, notches at k·c/(2d) | "make a Strat sound like a Les Paul neck"; useful daily |
| **ROOM** | early reflections by the image method (Allen & Berkley 1979) | "amp in a real room" without a reverb wash |
| **LOOPER** | record, overdub, undo (LEPP already has a looper class) | everyone uses one; huge everyday value |

### 14.5 The sweeter deal (to make the price obvious)
- Intro €49 (later €79); 3 activations; free updates for v1.x.
- **LEPP-Amp Free**: amp + tuner + EQ + 5 pedals. Builds the email list; upgrade inside the app.
- Kits on the page: Classic / Math / Texture / Fitter, "41+ pedals, 0.2 ms".
- Preset packs from your guitarist friend, included.
- Every pedal page: the sound (audio clip) + one line of its maths.

### 14.6 300 buyers in 90 days: what it takes (estimates, not promises)
- 300 / 90 days = 3.3 a day. At 2–3 % of product-page visitors buying, that is **~10,000–15,000 page visits** in 3 months.
- Sources:
  - YouTube creators: a 20k–50k-view video sends a few hundred visits, so you need **15–25 videos** (outreach to ~60 creators);
  - reseller featuring (newsletter or deal slot): the single biggest spike if you get one;
  - the free version's in-app upgrade;
  - shorts / Reels of the demos;
  - forums (KVR, Gearspace, Reddit).
- Timeline:
  - weeks 1–4: beta + free version + 5 videos;
  - weeks 5–6: launch at €49 on your store + 1 reseller;
  - weeks 6–13: creators, shorts, a mid-launch preset pack.
- Honest read: possible only with all of the above. Without the free version and creator outreach, expect tens, not hundreds.

---

## 15. Order: measured on the real pedals (`amp_bench x commute`)

Every pedal is always in the chain, fₙ(…f₂(f₁(x))). "Order doesn't matter" only means swapping two neighbours gives the same output, so the fitter never needs to try both.
Test: 3 s of plucked notes and a chord, only the two pedals on, amp stage and cab off, A→B vs B→A sample by sample, after 0.5 s of settling.

| Pair | Difference | Result |
|---|---|---|
| delay ↔ reverb | −143 dB | identical (float rounding) |
| delay ↔ acoustic | −143 dB | identical |
| volume ↔ reverb, volume ↔ acoustic | −142 dB | identical |
| boost ↔ delay | −144 dB | identical |
| reverb ↔ acoustic (body reflections off) | −142 dB | identical |
| reverb ↔ acoustic (body reflections on) | −20 dB | **different**: the acoustic pedal crosses L and R (stereo), the reverb mixes them; 2×2 stereo filters don't commute, like matrices |
| chorus ↔ acoustic, tremolo ↔ acoustic | −31 / −38 dB | faint (moving vs short filter: near-swap) |
| wah ↔ reverb / delay | −3 … −18 dB | different (the wah always moves: see findings) |
| octave ↔ wah | +2 dB | completely different (octave creates new notes) |
| OD ↔ reverb, sinh ↔ reverb, tape ↔ reverb | −9 … −16 dB | different (they bend the wave) |
| chorus ↔ reverb | −6 dB | different (chorus moves) |
| comp ↔ delay, comp ↔ wah | −8 … −11 dB | different (gain depends on level) |
| boost ↔ OD | −2 dB | completely different (boost sets how hard the OD is hit) |

**Findings (not changed yet):**
1. Volume / boost smoothers start at gain 1 and glide to the knob value: a ~10 ms fade-in at start-up. Small bug: start at the target.
2. The wah cannot be parked: its rate is clamped to ≥ 0.1 Hz and it is always LFO or auto. Feature gap: a "fixed / expression" mode (the cocked-wah tone).
3. Acoustic body reflections and the cab's room/width mix L and R: correct by design, but they make those pedals order-sensitive next to stereo pedals. The fitter's rule needs a "stereo-mixing" class.
4. Pedals that sum to mono (wah, OD, fuzz, octave, and most pedals, like real ones) collapse stereo from anything before them. The default chain already puts stereo effects after them.
5. The compressor at its default threshold (0.5) barely acts on a normal guitar level; review the default.

**Truly order-free group** (same filter on both channels, no movement, no distortion):
- delay, reverb, volume, clean boost (when no drive follows), Lepp-Eq, tone stack;
- acoustic and cab with room/width off;
- the planned STRING (fixed pitch) and PICKUP.

Everything else is order-sensitive, for one of four reasons: it creates new frequencies, it moves, it reacts to level, or it mixes stereo.

---

## 16. Fitting the order with gradients

### 16.1 Measured on the whole chain (`amp_bench x chainshuffle`, 8 pedals on at once)
Reference order comp, od, amp, mod, vol, acou, delay, reverb:
- the 4 order-free pedals shuffled among themselves (twice), or volume moved before the chorus: **identical** (−141 dB);
- delay before the chorus: −71 dB, inaudible;
- reverb before the amp: −7 dB, different;
- comp after the OD: −24 dB, different.

So inside one full chain, an order-free pedal can slide anywhere **between the same two order-sensitive neighbours** without changing the output. It still processes the sound; its place inside that stretch just doesn't matter.

### 16.2 Why that matters for gradient descent
The order is a choice, not a number, so it has no gradient by itself. Two ways to give it one:
- **Soft order (differentiable).** Each position p of the chain feeds the next with a weighted mix of all candidate pedals, Σⱼ w_{p,j}·fⱼ(input). The weights form a k×k matrix kept doubly-stochastic with Sinkhorn normalisation, which gives one pedal per position, each used once, as the temperature is lowered (Mena et al. 2018, Gumbel-Sinkhorn). The weights are optimised together with the knobs, the same idea as differentiable architecture search (Liu et al. 2019, DARTS). At the end the largest weight per position is taken (a hard order) and LM polishes the knobs.
  - Cost: k pedals × k positions = k² pedal runs per evaluation, plus k² order variables.
- **Order-free pedals must NOT be in the soft order.** Their order has exactly zero gradient: every arrangement gives the same output. They would add variables, slow every iteration (k² grows), and leave flat directions the optimiser wanders in. They get one fixed place inside their stretch.

**Example:**
- 8 active pedals all in the soft order: 64 pedal runs per evaluation and 64 order variables.
- Only the 4 order-sensitive ones (comp, OD, amp, chorus), with the other 4 fixed: 16 runs and 16 variables.

### 16.3 The recommended loop
1. Screen: which pedals matter for this target (section 10).
2. Split the active pedals into **order-sensitive** (creates frequencies, moves, reacts to level, mixes stereo) and **order-free**.
3. If there are ≤ 5 order-sensitive pedals: **try every order** (≤ 120), each with a short warm-started LM fit. It's exact and fast: no relaxation needed.
4. If there are more: the **soft order** of 16.2 over the sensitive ones only, jointly with the knobs (Adam; reverse-mode AD makes the k² variables cheap), then harden and polish with LM.
5. The order-free pedals keep a fixed slot in their stretch.
6. Verify the winner at full quality; offer the 2 best different orders as alternatives.

References: Mena, Belanger, Linderman & Snoek 2018, "Learning latent permutations with Gumbel-Sinkhorn networks" (ICLR); Liu, Simonyan & Yang 2019, "DARTS: Differentiable architecture search" (ICLR); Sinkhorn 1964 (doubly-stochastic scaling).

---


## Paper links for every planned pedal and the fitter

Direct links where checked; otherwise a Google Scholar search for the exact title.

| For | Paper | Link |
|---|---|---|
| FOLD | Esqueda, Pöntynen, Parker, Bilbao 2017, Virtual analog models of the Lockhart and Serge wavefolders | [open](https://mdpi.com/2076-3417/7/12/1328) |
| FOLD / f(x) (anti-aliasing) | Bilbao, Esqueda, Parker, Välimäki 2017, Antiderivative antialiasing for memoryless nonlinearities | [open](https://scholar.google.com/scholar?q=Antiderivative+antialiasing+for+memoryless+nonlinearities) |
| HARMONIC | Le Brun 1979, Digital waveshaping synthesis | [open](https://scholar.google.com/scholar?q=Digital+waveshaping+synthesis+Le+Brun) |
| HARMONIC | Arfib 1979, Digital synthesis of complex spectra by means of multiplication of nonlinear distorted sine waves | [open](https://scholar.google.com/scholar?q=Digital+synthesis+of+complex+spectra+by+means+of+multiplication+of+nonlinear+distorted+sine+waves) |
| EXP-Z | Lazzarini, Timoney 2010, Theory and practice of modified frequency modulation synthesis | [open](https://scholar.google.com/scholar?q=Theory+and+practice+of+modified+frequency+modulation+synthesis) |
| EXP-Z / Z-PLANE / sinh(z) | Lazzarini, Timoney 2010, New perspectives on distortion synthesis for virtual analog oscillators | [open](https://mural.maynoothuniversity.ie/4104/1/VL_New_perspectives.pdf) |
| Z-PLANE (Möbius) | Moorer 1976, The synthesis of complex audio spectra by means of discrete summation formulas | [open](https://scholar.google.com/scholar?q=The+synthesis+of+complex+audio+spectra+by+means+of+discrete+summation+formulas) |
| f(x) | Parker, Zavalishin, Le Bivic 2016, Reducing the aliasing of nonlinear waveshaping using continuous-time convolution | [open](https://scholar.google.com/scholar?q=Reducing+the+aliasing+of+nonlinear+waveshaping+using+continuous-time+convolution) |
| LORENZ | Lorenz 1963, Deterministic nonperiodic flow | [open](https://scholar.google.com/scholar?q=Deterministic+nonperiodic+flow+Lorenz) |
| LORENZ | Rössler 1976, An equation for continuous chaos | [open](https://scholar.google.com/scholar?q=An+equation+for+continuous+chaos+Rossler) |
| LORENZ | Slater 1998, Chaotic sound synthesis | [open](https://scholar.google.com/scholar?q=Chaotic+sound+synthesis+Slater+Computer+Music+Journal) |
| GLITCH | Collins 2002, The BBCut library | [open](https://scholar.google.com/scholar?q=BBCut+library+Collins) |
| GRAIN | Roads 2001, Microsound | [open](https://scholar.google.com/scholar?q=Microsound+Roads) |
| GRAIN | Truax 1988, Real-time granular synthesis with a digital signal processor | [open](https://scholar.google.com/scholar?q=Real-time+granular+synthesis+with+a+digital+signal+processor+Truax) |
| SPECTRA | Dolson 1986, The phase vocoder: a tutorial | [open](https://scholar.google.com/scholar?q=The+phase+vocoder+a+tutorial+Dolson) |
| SPECTRA / DROP | Laroche, Dolson 1999, Improved phase vocoder time-scale modification of audio | [open](https://scholar.google.com/scholar?q=Improved+phase+vocoder+time-scale+modification+of+audio) |
| DROP | Laroche, Dolson 1999, New phase-vocoder techniques for pitch-shifting, harmonizing and other exotic effects | [open](https://scholar.google.com/scholar?q=New+phase-vocoder+techniques+for+pitch-shifting+harmonizing+and+other+exotic+effects) |
| STRING | Karplus, Strong 1983, Digital synthesis of plucked-string and drum timbres | [open](https://scholar.google.com/scholar?q=Digital+synthesis+of+plucked-string+and+drum+timbres) |
| STRING | Jaffe, Smith 1983, Extensions of the Karplus-Strong plucked-string algorithm | [open](https://scholar.google.com/scholar?q=Extensions+of+the+Karplus-Strong+plucked-string+algorithm) |
| SWELL | Bello et al. 2005, A tutorial on onset detection in music signals | [open](https://scholar.google.com/scholar?q=A+tutorial+on+onset+detection+in+music+signals) |
| HARM-TREM / REVERSE | Zölzer (ed.) 2011, DAFX: Digital Audio Effects, 2nd ed. | [open](https://scholar.google.com/scholar?q=DAFX+Digital+Audio+Effects+Zolzer) |
| 12-STRING / MANDELBROT / FREQ SHIFT | Niemitalo 2003, 90-degree phase difference IIR allpass pair (the Hilbert pair they share) | [open](https://www.mikrocontroller.net/attachment/33904/hilbert_Olli_Niemitalo.pdf) |
| BARBER-POLE | Shepard 1964, Circularity in judgments of relative pitch | [open](https://scholar.google.com/scholar?q=Circularity+in+judgments+of+relative+pitch+Shepard) |
| FEEDBACK | Smith, Physical Audio Signal Processing (feedback / string loops) | [open](https://ccrma.stanford.edu/~jos/pasp/) |
| ROOM | Allen, Berkley 1979, Image method for efficiently simulating small-room acoustics | [open](https://scholar.google.com/scholar?q=Image+method+for+efficiently+simulating+small-room+acoustics) |
| PICKUP | Lindroos, Penttinen, Välimäki 2011, Parametric electric guitar synthesis | [open](https://scholar.google.com/scholar?q=Parametric+electric+guitar+synthesis+Lindroos) |
| Fitter: prior art | Steinmetz, Bryan, Reiss 2022, Style transfer of audio effects with differentiable signal processing | [open](https://arxiv.org/pdf/2207.08759) |
| Fitter: prior art | Steinmetz et al. 2024, ST-ITO: Controlling audio effects for style transfer with inference-time optimization | [open](https://arxiv.org/pdf/2410.21233) |
| Fitter: envelope | Röbel, Rodet 2005, Efficient spectral envelope estimation and its application to pitch shifting and envelope preservation | [open](https://scholar.google.com/scholar?q=Efficient+spectral+envelope+estimation+and+its+application+to+pitch+shifting+and+envelope+preservation) |
| Fitter: loss caveat | Turian, Henry 2020, I'm sorry for your loss: spectrally-based audio distances are bad at pitch | [open](https://scholar.google.com/scholar?q=spectrally-based+audio+distances+are+bad+at+pitch) |
| Fitter: order by gradient | Mena, Belanger, Linderman, Snoek 2018, Learning latent permutations with Gumbel-Sinkhorn networks | [open](https://scholar.google.com/scholar?q=Learning+latent+permutations+with+Gumbel-Sinkhorn+networks) |
| Fitter: order by gradient | Liu, Simonyan, Yang 2019, DARTS: Differentiable architecture search | [open](https://scholar.google.com/scholar?q=DARTS+Differentiable+architecture+search) |
| Libraries | Hogan 2014, Fast reverse-mode automatic differentiation using expression templates in C++ (Adept) | [open](https://www.met.reading.ac.uk/~swrhgnrj/publications/adept.pdf) |
| Order maths | Cartier, Foata 1969, Problèmes combinatoires de commutation et réarrangements | [open](https://scholar.google.com/scholar?q=Problemes+combinatoires+de+commutation+et+rearrangements+Cartier+Foata) |

---

## References
- Arfib, D. (1979). Digital synthesis of complex spectra by means of multiplication of nonlinear distorted sine waves. *JAES* 27(10).
- Bello, J. P. et al. (2005). A tutorial on onset detection in music signals. *IEEE TSAP* 13(5).
- Bilbao, S., Esqueda, F., Parker, J. D., Välimäki, V. (2017). Antiderivative antialiasing for memoryless nonlinearities. *IEEE Signal Processing Letters* 24(7).
- Chamberlin, H. (1985). *Musical Applications of Microprocessors*, 2nd ed.
- Chowdhury, J. (2019). Real-time physical modelling for analog tape machines. *DAFx-19*.
- Collins, N. (2002). The BBCut library. *ICMC*.
- Colonel, J. T., Reiss, J. D. (2021). Reverse engineering of a recording mix with differentiable digital signal processing. *JASA* 150(1).
- [Darabundit, C., Wedelich, R., Bischoff, P. (2019). Digital grey box model of the Uni-Vibe effects pedal. *DAFx-19*.](https://dafx.de/paper-archive/details/0S-hk54NkQyPwAQyruZITQ)
- Dattorro, J. (1997). Effect design, Part 1: Reverberator and other filters; Part 2: Delay-line modulation and chorus. *JAES* 45(9), 45(10).
- de Cheveigné, A., Kawahara, H. (2002). YIN, a fundamental frequency estimator for speech and music. *JASA* 111(4).
- Dolson, M. (1986). The phase vocoder: a tutorial. *Computer Music Journal* 10(4).
- [Esqueda, F., Pöntynen, H., Parker, J. D., Bilbao, S. (2017). Virtual analog models of the Lockhart and Serge wavefolders. *Applied Sciences* 7(12), 1328.](https://mdpi.com/2076-3417/7/12/1328)
- Gardner, W. G. (1995). Efficient convolution without input-output delay. *JAES* 43(3).
- Giannoulis, D., Massberg, M., Reiss, J. D. (2012). Digital dynamic range compressor design: a tutorial and analysis. *JAES* 60(6).
- Hayes, B., Shier, J., Fazekas, G., McPherson, A., Saitis, C. (2024). A review of differentiable digital signal processing for music and speech synthesis. *Frontiers in Signal Processing*.
- Hoffmann-Burchardi, R. (2008). Digital simulation of the diode ring modulator for musical applications. *DAFx-08*.
- [Hogan, R. J. (2014). Fast reverse-mode automatic differentiation using expression templates in C++. *ACM TOMS* 40(4). (Adept)](https://www.met.reading.ac.uk/~swrhgnrj/publications/adept.pdf)
- Holters, M., Zölzer, U. (2011). Physical modelling of a wah-wah effect pedal as a case study for application of the nodal DK method to circuits with variable parts. *DAFx-11*.
- Jaffe, D. A., Smith, J. O. (1983). Extensions of the Karplus-Strong plucked-string algorithm. *Computer Music Journal* 7(2).
- Jot, J.-M., Chaigne, A. (1991). Digital delay networks for designing artificial reverberators. *AES 90th Convention*.
- Karjalainen, M., Välimäki, V., Penttinen, H., Saastamoinen, H. (1999). More acoustic sounding timbre from guitar pickups. *DAFx-99*.
- Karplus, K., Strong, A. (1983). Digital synthesis of plucked-string and drum timbres. *Computer Music Journal* 7(2).
- Laakso, T. I., Välimäki, V., Karjalainen, M., Laine, U. K. (1996). Splitting the unit delay. *IEEE Signal Processing Magazine* 13(1).
- Laroche, J., Dolson, M. (1999). Improved phase vocoder time-scale modification of audio; and New phase-vocoder techniques for pitch-shifting. *IEEE TSAP* 7(3); *WASPAA*.
- [Lazzarini, V., Timoney, J. (2010). New perspectives on distortion synthesis for virtual analog oscillators. *Computer Music Journal* 34(1).](https://mural.maynoothuniversity.ie/4104/1/VL_New_perspectives.pdf)
- Lazzarini, V., Timoney, J. (2010). Theory and practice of modified frequency modulation synthesis. *JAES* 58(6).
- Le Brun, M. (1979). Digital waveshaping synthesis. *JAES* 27(4).
- Lorenz, E. N. (1963). Deterministic nonperiodic flow. *J. Atmos. Sci.* 20(2).
- McLeod, P., Wyvill, G. (2005). A smarter way to find pitch. *ICMC*.
- Moorer, J. A. (1976). The synthesis of complex audio spectra by means of discrete summation formulas. *JAES* 24(9). (1979) About this reverberation business. *CMJ* 3(2).
- Moulines, E., Charpentier, F. (1990). Pitch-synchronous waveform processing techniques for text-to-speech synthesis using diphones. *Speech Communication* 9.
- Nercessian, S. (2020). Neural parametric equalizer matching using differentiable biquads. *DAFx-20*.
- [Niemitalo, O. (2003). 90-degree phase difference IIR allpass pair (note).](https://www.mikrocontroller.net/attachment/33904/hilbert_Olli_Niemitalo.pdf)
- Pakarinen, J., Yeh, D. T. (2009). A review of digital techniques for modeling vacuum-tube guitar amplifiers. *Computer Music Journal* 33(2).
- Parker, J. (2011). A simple digital model of the diode-based ring-modulator. *DAFx-11*.
- Parker, J. D., Zavalishin, V., Le Bivic, E. (2016). Reducing the aliasing of nonlinear waveshaping using continuous-time convolution. *DAFx-16*.
- Peterson, G. E., Barney, H. L. (1952). Control methods used in a study of the vowels. *JASA* 24(2).
- Reiss, J. D., McPherson, A. (2014). *Audio Effects: Theory, Implementation and Application*. CRC Press.
- Roads, C. (2001). *Microsound*. MIT Press.
- Röbel, A., Rodet, X. (2005). Efficient spectral envelope estimation and its application to pitch shifting and envelope preservation. *DAFx-05*.
- Rössler, O. E. (1976). An equation for continuous chaos. *Physics Letters A* 57(5).
- Schroeder, M. R. (1962). Natural sounding artificial reverberation. *JAES* 10(3). (1965) New method of measuring reverberation time. *JASA* 37.
- Slater, D. (1998). Chaotic sound synthesis. *Computer Music Journal* 22(2).
- Smith, J. O., Serafin, S., Abel, J., Berners, D. (2002). Doppler simulation and the Leslie. *DAFx-02*.
- [Steinmetz, C. J., Bryan, N. J., Reiss, J. D. (2022). Style transfer of audio effects with differentiable signal processing. *JAES*. arXiv:2207.08759.](https://arxiv.org/pdf/2207.08759)
- [Steinmetz, C. J. et al. (2024). ST-ITO: Controlling audio effects for style transfer with inference-time optimization. *ISMIR 2024*. arXiv:2410.21233.](https://arxiv.org/pdf/2410.21233)
- Steinmetz, C. J., Reiss, J. D. (2020). auraloss: audio-focused loss functions in PyTorch. *DMRN+15*.
- Truax, B. (1988). Real-time granular synthesis with a digital signal processor. *Computer Music Journal* 12(2).
- Turian, J., Henry, M. (2020). I'm sorry for your loss: spectrally-based audio distances are bad at pitch. *ICBINB @ NeurIPS*.
- Välimäki, V., Parker, J. D., Savioja, L., Smith, J. O., Abel, J. S. (2012). Fifty years of artificial reverberation. *IEEE TASLP* 20(5).
- Yamamoto, R., Song, E., Kim, J.-M. (2020). Parallel WaveGAN (multi-resolution STFT loss). *ICASSP*.
- [Yeh, D. T., Smith, J. O. (2006). Discretization of the '59 Fender Bassman tone stack. *DAFx-06*.](https://dafx.de/paper-archive/details/bbvGpyU59H2nHvV3Iamezg)
- Yeh, D. T., Abel, J. S., Smith, J. O. (2007). Simulation of the diode limiter in guitar distortion circuits by numerical solution of ordinary differential equations. *DAFx-07*.
- Zavalishin, V. (2012/2018). *The Art of VA Filter Design*. Native Instruments.
- Zölzer, U. (ed.) (2011). *DAFX: Digital Audio Effects*, 2nd ed. Wiley.
- Lorenz system integration: Press, W. H. et al. (2007). *Numerical Recipes*, 3rd ed. (RK4).
- Cartier, P., Foata, D. (1969). *Problèmes combinatoires de commutation et réarrangements*. Springer LNM 85. (Normal form for sequences with commuting letters.)
- Mazurkiewicz, A. (1977). Concurrent program schemes and their interpretations. DAIMI Report PB-78, Aarhus. (Traces.)
