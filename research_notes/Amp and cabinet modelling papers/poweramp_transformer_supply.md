# Power amp, phase inverter, output transformer, supply and speaker-load modelling

Scope: real-time DSP models of the stages after the preamp, compared with LEPP's current power amp (class A/AB push-pull, 4 tube types, bias, sag, watts, NFB with presence and resonance, 2-8x oversampling). Research budget was limited (about 12 tool calls). Several PDFs were paywalled or would not fetch, so CPU figures are mostly missing (see Gaps).

## Pentode/beam tetrode models, screen current, push-pull with phase inverter

### Takeaway
The standard real-time building blocks are Koren-style power tube equations (Cohen & Helie 2010), physically motivated fitted triode models (Dempwolf, Holters & Zoelzer 2011), and the Cardarelli model. Macak & Schimmel (2010, 2011) cover the whole chain including a phase splitter and push-pull stage, at several levels of complexity.

### Cited Findings
- Cohen & Helie, "Real-Time Simulation of a Guitar Power Amplifier", DAFx-2010 (Graz). Covers a class A single-ended stage. Compares Koren-based triode and power tube models and expresses beam tetrode/pentode characteristics as Koren parameters. The output transformer is built from datasheet values. The circuit is a nonlinear DAE solved in extended state-space form and shipped as VST plug-ins. The page claims "efficient and stable" simulation but gives no CPU numbers. — [DAFx archive](https://dafx.de/paper-archive/details/yZNxN3FPA2HJUN5vKmCG0A)
- Dempwolf, Holters & Zoelzer, "A Triode Model for Guitar Amplifier Simulation with Individual Parameter Fitting", AES 131st Convention, 2011. The DAFx version is titled "A Physically-motivated Triode Model for Circuit Simulations". The equations are simple and continuously differentiable, include grid current, and are fitted to measured tubes. — [AES e-lib 16033](https://www.aes.org/e-lib/browse.cfm?elib=16033); [DAFx archive](https://dafx.de/paper-archive/details/MGMeIyM6_9oAzOgKCuzEqw)
- Dempwolf, PhD dissertation (Helmut Schmidt University Hamburg, 2012, in German). Covers tube modelling in full. — [PDF](https://www.hsu-hh.de/ant/wp-content/uploads/sites/699/2019/10/Dempwolf_Diss_Druckversion.pdf)
- Giampiccolo et al., DAFx-2023. Propose a quadric-surface triode model that runs about 4.6x faster than the Cardarelli ("Cardarilli") model with comparable accuracy when grid current is negligible. Koren and Cardarelli are named as the two established models. — [PDF](https://re.public.polimi.it/retrieve/a1844311-c89f-4257-a993-126fe4a5304c/GiampiccoloEtAl_DAFx23.pdf)
- Macak, DAFx-2010. Simulates a triode preamp, phase splitter and push-pull amp, with the output transformer treated as ideal. — summarized via [search results](https://typeset.io/pdf/real-time-guitar-tube-amplifier-simulation-using-an-2r8q2vlxn6.pdf) (not verified first-hand)
- Macak & Schimmel, "Simulation of a Vacuum-Tube Push-Pull Guitar Power Amplifier", DAFx-2011 (Paris). Push-pull stage with output transformer and loudspeaker influence, at several complexity levels, aiming for an accuracy/efficiency trade-off. — [DAFx archive](https://dafx.de/paper-archive/details/IV9AdFRgtfFewuNXM7JAfA)
- Dunkel et al., DAFx-2016. Fender Bassman 5F6-A preamp in WDF form, using the Dempwolf triode with Newton iteration at a 25-port R-type root adapter. Shows how costly multi-tube WDF roots get. — [PDF](https://www.dafx.de/paper-archive/2016/dafxpapers/40-DAFx-16_paper_35-PN.pdf)
- Yeh & Smith, DAFx-2008. Compares WDF and nonlinear state-space (K-method) formulations. — [DAFx archive](https://dafx.de/paper-archive/details/gZvqz8Bk39w9LqNNr1SDlg)
- Pakarinen & Yeh, "A Review of Digital Techniques for Modeling Vacuum-Tube Guitar Amplifiers", Computer Music Journal, 2009. Survey paper. — [PDF copy](https://www.effectrode.com/wp-content/uploads/2018/08/a_review_of_digital_techniques_for_modeling_guitar_amplifiers.pdf); [Muse](https://muse.jhu.edu/article/266412)

### Inferences
- What these models add over LEPP's simplified stage: per-tube plate curves (Koren pentode parameters for EL34/6L6/EL84/6550), grid-current conduction on the coupling caps (the root of blocking and bias excursion), and in the circuit-level papers an explicit phase inverter whose two outputs are asymmetric. The LTP imbalance gives even harmonics that LEPP's symmetric push-pull lacks.
- A cheap upgrade: model the LTP as two Koren triodes with a mismatch parameter and per-side coupling-cap/grid-leak RC with grid-conduction diodes. That gives bias shift and blocking without a full Newton solve.

### Gaps
- No source was fetched on the screen-grid current model (for example Koren's screen-current formula, or screen-supply droop). The Cardarelli pentode details and the Dempwolf pentode extension were not verified.
- No CPU figures were obtained for Cohen & Helie or Macak & Schimmel; their PDFs were not read.

## Output transformer: hysteresis, saturation, leakage, capacitance

### Takeaway
Three routes are documented: (1) Paiva/Pakarinen 2011, a WDF gyrator-capacitor model with nonlinearity and leakage that runs in real time; (2) Holters & Zoelzer 2016, Jiles-Atherton recast as a time ODE inside a state-space framework; (3) a 2023 data-driven RNN hysteresis one-port in WDF. Measured transformer distortion sits only at low frequencies.

### Cited Findings
- Paiva, Pakarinen, Valimaki & Tikander, "Real-Time Audio Transformer Emulation for Virtual Tube Amplifiers", EURASIP J. Advances in Signal Processing, 2011. A WDF model using the gyrator-capacitor analogy, with nonlinear core plus leakage inductance, covering a single-ended output chain. Runs in real time in BlockCompiler. In measured Fender and Hammond transformers the distortion appears only below about 100 Hz (Fender) and 30 Hz (Hammond). — [Springer PDF](https://link.springer.com/content/pdf/10.1155%2F2011%2F347645.pdf) (paywall redirect; figures from search summary)
- Holters & Zoelzer, "Circuit Simulation with Inductors and Transformers Based on the Jiles-Atherton Model of Magnetization", DAFx-2016 (Brno). Recasts J-A as a differential equation in time so it fits their circuit simulation framework (the ACME.jl state-space line of work). Validated on three simple circuits. The archive page gives no real-time cost. — [DAFx archive](https://dafx.de/paper-archive/details/S76rs5EkqeCL6m2FH0TDaQ)
- EURASIP JASMP, 2023 (article 10.1186/s13636-023-00277-8). Data-driven rate-dependent hysteresis with an RNN in a single WDF one-port, applied to a tube amp output stage with a nonlinear transformer. — [article figures](https://asmp-eurasipjournals.springeropen.com/articles/10.1186/s13636-023-00277-8/figures/14); [DOAJ](https://doaj.org/article/ce82677e70f84a40923c88ce9fb28a64)
- Giampiccolo et al., JAES 2022. A parallel Hierarchical Scattering Iterative Method (parHSIM) in C++, tested on a guitar output stage with a nonlinear transformer, with a speedup over serial HSIM. — [PDF](https://re.public.polimi.it/bitstream/11311/1217627/1/GiampiccoloEtAl_JAES_2022.pdf)

### Inferences
- Because the measured distortion is confined to LF, a cheap approximation is valid: integrate the primary voltage to get flux (a leaky integrator), drive a saturating or hysteretic B-H function (a static tanh or a simplified J-A), and differentiate back. Add a series leakage-L / shunt-C second-order lowpass for the top end. This gives the level- and frequency-dependent bass "fart" that LEPP lacks.
- Full J-A needs a per-sample implicit solve, so its cost is higher than a waveshaper but small next to a multi-tube Newton root. That is an inference only; no measured figure was obtained.

### Gaps
- Najnudel's port-Hamiltonian transformer and magnetics work was not searched. CPU figures for J-A in real time were not found. Interwinding capacitance values were not verified from a source.

## Speaker load interaction

### Takeaway
A tube power amp with little or no NFB has a high output impedance and acts close to a current/transconductance source, so its output voltage follows the speaker's impedance curve (LF resonance bump, rising inductive top). NFB reduces this. Fractal models it with a high-order impedance curve per cabinet.

### Cited Findings
- Fractal forum: the speaker impedance control simulates the load's effect on the amp response, which ranges from huge to inaudible depending on design. Less NFB gives a stronger reaction. A tube power amp is "essentially a transconductance amplifier", while solid-state amps are nearly independent of the load. — [Fractal forum](https://forum.fractalaudio.com/goto/post?id=592279); [Speaker Page thread](https://forum.fractalaudio.com/threads/the-speaker-page.108172/)
- Axe-Fx III firmware 11.0 added high-order speaker impedance modelling from nearly 50 measured cabinets. Choosing an amp loads a matching curve by default. — [Fractal forum](https://forum.fractalaudio.com/threads/axe-fx-iii-firmware-version-10-02.155004/latest) (forum post, not official docs)
- Macak & Schimmel 2011 include loudspeaker influence in the push-pull simulation. — [DAFx archive](https://dafx.de/paper-archive/details/IV9AdFRgtfFewuNXM7JAfA)
- Aiken: the main feel difference with NFB is a higher damping factor. Non-NFB amps also transition more smoothly into distortion. — [Aiken, What is Negative Feedback](https://aikenamps.com/index.php/what-is-negative-feedback)

### Inferences
- Implementation: a Thevenin source (open-loop output impedance Ro reflected through the OT turns ratio) drives Z_spk(s), modelled as Re + sLe (or a semi-inductor) plus a parallel RLC for the resonance. The voltage divider Z/(Ro+Z) becomes a filter, placed inside the NFB loop so that feedback partly flattens it. That matches the Fractal statements. Cost is a few biquads.

### Gaps
- No primary measured impedance data (for example a V30 Zmax around 100 Hz) was fetched. No Fractal wiki page was readable (HTTP 403).

## Power supply: rectifier, sag, ripple, bias excursion, bloom

### Takeaway
Fractal splits supply behaviour into Supply Sag (virtual series resistance), B+ Time Constant (virtual capacitance; about 10 ms typical) and Bias Excursion (grid-conduction shift from AB toward B, which leads to blocking), with a separate excursion time. LEPP's SAG covers only the first of these.

### Cited Findings
- B+ Time Constant sets the virtual supply capacitance: more capacitance is slower; lower values feel bouncier, higher values tighter. Supply Sag sets the virtual resistance. About 10 ms is cited as typical. — [Fractal forum](https://forum.fractalaudio.com/threads/b-time-constant.46615/post-608766); [post](https://forum.fractalaudio.com/goto/post?id=608730)
- Bias excursion pushes the amp from class AB toward B, and too much gives "blocking distortion". It is independent of sag/variac. A separate Excursion Time controls how breakup builds up. — [Fractal forum: Bias Excursion](https://forum.fractalaudio.com/threads/bias-excursion.99698/); [post](https://forum.fractalaudio.com/goto/post?id=2194681)
- Aiken, "What is Sag?". Covers the background on rectifier and supply droop. — [Aiken](https://aikenamps.com/index.php/what-is-sag)
- ampbooks.com (Richard Kuehnel) has DSP-oriented pages on power supply modelling, bias excursion calculators and class-AB ripple. — [power supply](https://ampbooks.com/mobile/dsp/power-supply/); [bias excursion](https://www.ampbooks.com/mobile/amplifier-calculators/bias-excursion); [class AB ripple](https://ampbooks.com/mobile/classic-circuits/class-AB-ripple/)

### Inferences
- Gaps against LEPP: add a rectifier model (tube rectifier = larger series R, silicon = small), a separate screen-supply node (an RC after a choke) that droops on its own, 100/120 Hz ripple injected in proportion to load current (push-pull cancels most of it, unbalanced bias leaks it), and grid-conduction bias excursion with its own time constant. All of these are cheap one-pole states updated at a decimated rate.

### Gaps
- Contents of the ampbooks pages were not fetched. No academic paper specifically on tube rectifier sag was found in this pass.

## Negative feedback, presence, resonance/depth

### Takeaway
Presence and resonance work by removing HF or LF from the feedback signal, so the boost range equals the amount of feedback. They interact with the speaker impedance through the amp's output impedance.

### Cited Findings
- Resonance cuts LF in the feedback loop. "The amount of boost is equal to the amount of negative feedback." — [Aiken](https://aikenamps.com/index.php/what-is-negative-feedback)
- A design example uses a 5K presence pot and a 100K feedback resistor. The amount of feedback sets the presence range. — [Aiken, Designing for Global NFB](https://aikenamps.com/index.php/designing-for-global-negative-feedback)
- The original Fender presence acted on the NFB loop. — [Wikipedia](https://en.wikipedia.com/wiki/Presence_(amplification))
- A patent on frequency-selective presence/resonance damping-factor controls exists. — [US 5197102](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/5197102)

### Inferences
- With an explicit Ro and Z_spk, LEPP's resonance control would boost the speaker bump itself (the 5150/Mesa "depth" thump) rather than acting as a plain EQ. That matters for tight chug: high NFB plus a resonance shelf gives a tight but deep low end.

### Gaps
- Specific Marshall/Mesa/5150/Fender NFB component values were not gathered (valvewizard presence page returned 404).

## Measured behaviours to validate against

### Takeaway
Few published validation datasets were found. The usable ones are the transformer LF distortion thresholds (Paiva 2011) and the impedance-dependence statements from Fractal.

### Cited Findings
- Transformer distortion appears only below about 100 Hz (Fender) and 30 Hz (Hammond). — [Paiva et al. 2011](https://link.springer.com/content/pdf/10.1155%2F2011%2F347645.pdf)
- One forum user claims that some modellers' "power amp" is just a soft-clip waveshaper. This is anecdotal. — [Fractal forum](https://forum.fractalaudio.com/goto/post?id=2232426)
- DDSP Guitar Amp (2024) is an interpretable differentiable amp model and a possible neural or grey-box benchmark. — [arXiv 2408.11405](https://arxiv.org/pdf/2408.11405)

### Gaps
- No published power-compression curves or harmonic-vs-level spectra for specific amps were found. Suggested in-house tests: output vs input sweep at 3 levels with a reactive load, a 40 Hz burst for OT saturation, and a step-burst for sag/excursion recovery time.
