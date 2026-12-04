# Real-time digital modelling of guitar amp preamp and tone stack circuits

Scope note: this was a short research pass (8 tool calls). Items marked [UNVERIFIED] come from general knowledge of the literature, not from a page fetched in this pass. Check them before citing them.

## Wave digital filters (WDFs) for triode stages and tone stacks

### Takeaway
WDFs are the main physically based method that runs in real time. Single-triode stages can be solved explicitly, or with a few Newton steps at the root. Since about 2015, R-type adaptors (Werner/Smith) handle non-series/parallel topologies such as the tone stack, and several nonlinearities can be grouped at one root solved by Newton iteration (Bassman 5F6-A: 4 triodes, 25-port root). chowdsp_wdf is the practical C++ route.

### Cited Findings
- Werner, Smith, Abel, DAFx-15: they derive R-type adaptors from Modified Nodal Analysis for non-series/parallel topologies. Case studies are the Bassman tone stack and the Tube Screamer tone/volume stage. — [DAFx archive](https://dafx.de/paper-archive/details/dFlSsTeUmyOhfdA7HIi7Aw)
- Werner et al., DAFx-16/17: all non-adaptable elements (the nonlinearities) are grouped at the root of the tree and joined to standard subtrees through an R-type adaptor, then solved with iterative zero-finding. — [DAFx-16 paper](https://www.dafx.de/paper-archive/2016/dafxpapers/39-DAFx-16_paper_14-PN.pdf)
- Dunkel, Rest, Werner, Olsen, Smith, DAFx-16 (best paper award): the Fender Bassman 5F6-A preamp with 4 triodes simulated together, using the Dempwolf triode model and Newton iteration at a 25-port R-type root. They report that grid current becomes an appreciable fraction of cathode current at high volume. — [DAFx archive](https://dafx.de/paper-archive/details/D55omfyIRYck-aEax3691Q), [PDF](https://www.dafx.de/paper-archive/2016/dafxpapers/37-DAFx-16_paper_53-PN.pdf)
- RT-WDF (Rest, Werner et al., DAFx-16): a modular C++ real-time WDF library with a common-cathode triode example. — [PDF](https://www.dafx.de/paper-archive/2016/dafxpapers/40-DAFx-16_paper_35-PN.pdf)
- D'Angelo, Pakarinen, Välimäki, IEEE TASLP 2013: new WDF triode models that need about 50% less CPU time than earlier ones and are suitable for real time. — (from search snippet; [Aalto repository](https://aaltodoc.aalto.fi/server/api/core/bitstreams/c94fca6e-463e-4f8e-a25d-9dce4aa4e8c8/content))
- Giampiccolo, Bernardini, Sarti et al., DAFx-23 and JAES 2022: vacuum tubes modelled as nonlinear 3-port elements in the wave domain, compared with one another for real-time use. — [DAFx-23](https://re.public.polimi.it/retrieve/a1844311-c89f-4257-a993-126fe4a5304c/GiampiccoloEtAl_DAFx23.pdf), [JAES 2022](https://re.public.polimi.it/bitstream/11311/1217627/1/GiampiccoloEtAl_JAES_2022.pdf)
- Mačák, Holters, Schimmel, DAFx-12: a two-triode Fender-type preamp with tone stack, comparing nonlinear WDFs with the DK method and with approximation for real time. — [PDF](https://www.hsu-hh.de/ant/wp-content/uploads/sites/699/2017/10/Mačák-Holters-Schimmel-2012-Simulation-of-Fender-Type-Guitar-Preamp-using-Approximation-and-State-Space-Model.pdf)
- chowdsp_wdf (Chowdhury, 2022, arXiv 2210.12554): a header-only C++ library with run-time and compile-time APIs, R-type adaptors, SIMD and deferred adaptor updates. The paper reports better run-time performance than other WDF libraries. A DAFx-26 paper by Chowdhury and Rau describes a newer toolchain that generates static code. — [arXiv](https://arxiv.org/abs/2210.12554), [GitHub](https://github.com/Chowdhury-DSP), [DAFx26](https://www.dafx.de/paper-archive/2026/papers/DAFx26_paper_23.pdf)
- Karjalainen and Pakarinen (ICASSP 2006) built an early WDF triode stage with a one-sample delay to break the delay-free loop. [UNVERIFIED]
- Pakarinen and Yeh, "A review of digital techniques for modeling vacuum-tube guitar amplifiers," Computer Music Journal 2009. — [PDF copy](https://www.effectrode.com/wp-content/uploads/2018/08/a_review_of_digital_techniques_for_modeling_guitar_amplifiers.pdf)

### Inferences
- What a WDF triode stage adds over our static waveshaper: the cathode RC, plate load, coupling cap and grid-current loading all interact with the tube, so the bias moves with the signal. A cascade of static stages followed by separate HPFs cannot do this.
- Cost: one triode solved with 1 to 3 Newton iterations per sample at 4 to 8x oversampling is feasible on a modern CPU. A 4-triode, 25-port root is heavier, but DAFx-16 still ran it in real time.

### Gaps
- No measured CPU figures were collected for a common benchmark. The papers report results on different platforms.

## State-space, DK method and K method, with precomputed tables

### Takeaway
The nodal DK method (Yeh 2009 thesis; Holters and Zölzer) turns a schematic into a nonlinear state-space model: x[n+1] = A x + B u + C f(v), v = D x + E u + F f(v). The implicit nonlinear part is solved by Newton iteration or by a precomputed table over a low-dimensional input. ACME.jl (Holters) automates the derivation.

### Cited Findings
- Yeh 2009 Stanford thesis, "Digital Implementation of Musical Distortion Circuits by Analysis and Simulation": covers the K method / state-space approach, tone stack analysis and bilinear discretisation. — [PDF](https://ccrma.stanford.edu/~dtyeh/papers/DavidYehThesisdoublesided.pdf)
- Holters and Zölzer, EUSIPCO 2015, "A generalized method for the derivation of non-linear state-space models from circuit schematics," pp. 1073–1077. — [researchr](https://researchr.org/publication/HoltersZ15)
- The DK method gives a systematic nonlinear state-space model of a circuit (Holters and Zölzer DAFx work). Brandtsegg, DAFx-15, looked at making the iterative solver robust for distortion circuits. — [DAFx-15 proceedings](https://www.ntnu.edu/dafx15/proceedings)
- Automatic decomposition of nonlinear equation systems (Holters/Zölzer DAFx) breaks the system into smaller independent nonlinear subsystems. — [DAFx archive](https://dafx.de/paper-archive/details/zpy7FDHEZoOs0r1nNKEjgA)
- Mačák et al. 2012: state-space model with approximation (tables) for a Fender preamp. — link above
- ACME.jl: a Julia package by Holters that implements this method and generates state-space models from netlists. [UNVERIFIED in this pass; github.com/HSU-ANT/ACME.jl]

### Inferences
- With a 1-D or 2-D nonlinear core per stage (for example grid voltage and cathode voltage), the solution can be tabulated, like our current bisection table but including state. This keeps the cost close to a waveshaper and adds the memory effects.

### Gaps
- No table-size and interpolation-error figures were collected.

## Dynamic triode effects a static curve misses

### Takeaway
Grid current through the coupling cap and grid-leak resistor shifts the bias, and the cathode bypass cap stores bias memory. Together they make the distortion depend on signal history, which is "blocking" or bias-excursion behaviour. Grid current also clips the positive grid swing asymmetrically. These are the main dynamic effects; commercial units (Axe-Fx, Helix) model bias excursion. For tight low-tuned chugs, this is the source of the "farting out" or bloom that static cascades lack, or wrongly lack. [Audibility claim is an inference]

### Cited Findings
- Grid current flowing from grid to cathode charges the grid capacitor, because the capacitor blocks DC. This shifts the bias dynamically and can cut off the device (blocking distortion). A cathode bypass cap holds bias memory and responds slowly, so distortion depends on signal history. — [Pakarinen & Yeh review](https://www.effectrode.com/wp-content/uploads/2018/08/a_review_of_digital_techniques_for_modeling_guitar_amplifiers.pdf)
- Dempwolf, Holters, Zölzer, "A physically-motivated triode model for circuit simulations" (DAFx-11): simple physically motivated equations focused on grid current, which can be fitted to individual tubes. — [DAFx archive](https://dafx.de/paper-archive/details/MGMeIyM6_9oAzOgKCuzEqw)
- Grid current loads the upstream network and compresses positive grid swings, which gives asymmetry and 2nd-harmonic content. At higher drive the output becomes more symmetric and 3rd-order dominant. — [ampbooks preamp DSP](https://ampbooks.com/mobile/dsp/preamp)
- Axe-Fx II exposes Bias Excursion, Excursion Time and Recovery Time parameters. The excursion pushes the power amp from AB toward B (this is a power-amp example, but the same mechanism applies to preamp grids). — [Fractal forum](https://forum.fractalaudio.com/threads/bias-excursion.99698/)
- Axe-Fx II and later, and Line 6 Helix, include tweakable bias excursion. — [diyAudio post](https://www.diyaudio.com/community/goto/post?id=7226235)
- Cathode followers run hot draw grid current on positive half-cycles and give smooth distortion. Fractal improved its CF model in the Quantum firmware. — [Valve Wizard](https://valvewizard.co.uk/dccf.html), [Fractal forum](https://forum.fractalaudio.com/threads/cathode-follower-again-no-rocket-science.74247/page-4)
- A bias-excursion calculator for estimating the effect is on ampbooks. — [ampbooks](https://www.ampbooks.com/mobile/amplifier-calculators/bias-excursion)

### Inferences (cheap models for our cascade)
- Grid current / blocking: before each waveshaper, model the coupling cap C feeding the grid-leak resistor Rg as a one-pole state. When v_grid > ~0 V, add a diode-like conduction (Rgk ~ 1–2 kΩ) that charges C. Solving this needs one implicit scalar equation per sample, which can be tabulated. This replaces our pure HPF, and the stage bias becomes v_C.
- Cathode bypass: carry the cathode voltage Vk as a state. The effective grid drive is v_g − Vk, and Vk follows the average cathode current through Rk||Ck. A slow time constant (Rk·Ck ≈ 1.5k × 22µ ≈ 33 ms) gives compression and bloom. It also gives a frequency-dependent gain shelf, which our static curve lacks.
- Miller capacitance: an input one-pole LPF with C_in ≈ Cgk + (1+A)·Cgp. Here A is the stage gain, so the cutoff tracks the gain setting. The value is roughly 1.6 pF·(1+~60) ≈ 100 pF. With a 68k grid stopper plus source impedance, the corner is in the tens of kHz. Cheap, and it tames fizz. [numbers approximate]
- For metal chugs: low-frequency energy into the grid drives the largest bias excursions. That is why high-gain designs cut lows early (small coupling caps, a TS boost). A TIGHT HPF before the first stage combined with a real grid-current/coupling-cap model gives realistic chug recovery.

### Gaps
- No peer-reviewed listening test found that ranks these effects by audibility for palm-muted metal.

## Tone stack modelling and placement; pre-distortion EQ

### Takeaway
The Yeh & Smith (DAFx-06) closed form gives the 3rd-order FMV transfer function as a function of the knobs. Discretise it with a bilinear transform each time a knob changes. Fender, Marshall and Vox stacks are the same circuit with different values. A WDF with an R-type adaptor (Werner 2015) is an equivalent alternative that also models loading. High-gain amps often place the stack after the gain stages, which is why "post-distortion EQ" acts as it does, and why pre-distortion tightening (TS-style mid hump, HPF) shapes the gain.

### Cited Findings
- Yeh and Smith, "Discretization of the '59 Fender Bassman Tone Stack," DAFx-06: symbolic analysis and closed-form continuous- and discrete-time coefficients. The controls are not orthogonal. The expressions serve to check WDF implementations. — [DAFx archive](https://dafx.de/paper-archive/details/bbvGpyU59H2nHvV3Iamezg), [Yeh tone stack page](https://ccrma.stanford.edu/%7Edtyeh/tonestack)
- Most tone stacks (Fender, Marshall, Vox) are the same circuit with different component values. — [Yeh CCRMA page](https://ccrma.stanford.edu/%7Edtyeh/tonestack)
- An open-source implementation with presets for many amps is CAPS ToneStack.cc (Tim Goetze), based on Yeh's coefficients. — [source](https://sources.debian.org/src/caps/0.9.23-1/ToneStack.cc/)
- ampbooks has a tone stack DSP tutorial. — [ampbooks](https://ampbooks.com/mobile/dsp/tonestack)
- The Tube Screamer tone/volume stage was modelled with an R-type WDF. — [Werner DAFx-15](https://dafx.de/paper-archive/details/dFlSsTeUmyOhfdA7HIi7Aw)
- Pedal-level physically informed simplified models are in Yeh, Abel, Smith, DAFx-07, "Simplified, physically-informed models of distortion and overdrive guitar effects pedals." — [DAFx archive](https://dafx.de/paper-archive/details/mIq7vlQKu6pUlF467vvhgw)
- Baxandall stacks, the Vox top-boost and the Mesa Mark (pre-gain stack in the Mark series) are not covered by fetched sources here. [UNVERIFIED: Mesa Mark series places the tone stack early in the chain; 5150/Rectifier and most Marshall-style high-gain designs place it after the preamp gain stages, before the power amp.]

### Inferences
- Our FMV mode is likely already Yeh-correct if it uses those coefficients. The missing part is loading: the stack's source impedance (a cathode follower ≈ 1 kΩ, or a plate ≈ 38k) and the following load change the curve. Include these resistances in the closed form or use a WDF.

### Gaps
- No source found that gives Baxandall closed forms directly. These can be derived the same way.

## Input stage: pickup/cable loading and level calibration

### Takeaway
A pickup is a resonant RLC source (L of a few H, a few kΩ, plus cable capacitance). The 1 MΩ amp input and cable capacitance set a resonant peak at roughly 2–5 kHz. Waveshaper thresholds are in volts, so the absolute input level (dBu or volts to digital full scale) decides how hard stage 1 is driven. Mis-calibration is the most common reason a physically modelled amp "sounds wrong".

### Cited Findings
- No fetched source covered this in this pass. [UNVERIFIED]

### Inferences
- Define a fixed mapping, for example 0 dBFS = +X dBu at the interface input. Humbuckers peak at roughly 1–2 V peak on hard picking, which drives the grid of a 12AX7 biased around −1.5 to −2 V into grid current. Expose an input-level trim, as Fractal and Neural DSP do.

### Gaps
- Interface-specific calibration figures and pickup-loading papers were not collected. A follow-up search is needed (for example on pickup electrical models such as Mottier/Paté).
