# EMA Synthesis – A Mathematical Framework for Compact Instrument/Sound Modelling

  

*May 2026 ~ Athens*

  

---

  

## Table of Contents

  
1. [Mathematical Framework](#1-mathematical-framework)

1.1. [Fractional‑order derivatives as frequency‑domain filters](#11-fractional‑order-derivatives-as-frequency‑domain-filters)

1.2. [From scalar to matrix‑valued exponent](#12-from-scalar-to-matrix‑valued-exponent)

1.3. [Importance of matrix size \(K\)](#13-importance-of-matrix-size-k)

1.4. [Resynthesis and interpolation between notes](#14-resynthesis-and-interpolation-between-notes)

1.4.1. [Exact match – cloning](#141-exact-match--cloning)

1.4.2. [No exact match – interpolation](#142-no-exact-match--interpolation)

1.4.3. [Interpolation levers (user parameters)](#143-interpolation-levers-user-parameters)

1.4.4. [Interpolation technique](#144-interpolation-technique)

1.4.5. [Summary of the decision flow](#145-summary-of-the-decision-flow)

1.5. [Mathematical distinction and RMS improvement](#15-mathematical-distinction-and-rms-improvement)

2. [History of Development: From Local Filter to True Matrix Derivative](#2-history-of-development-from-local-filter-to-true-matrix-derivative)

2.1. [Scalar Degree Derivative (global filter)](#21-scalar-degree-derivative-global-filter)

2.2. [Track‑Coupled Matrix Derivative](#22-track‑coupled-matrix-derivative)

2.3. [Comparison of the two approaches](#23-comparison-of-the-two-approaches)

2.4. [Matrix Derivative vs. plain linear layer](#24-matrix-derivative-vs-plain-linear-layer--a-direct-comparison)

3. [Experiments](#3-experiments)

3.1. [Experiment A: Interpolation accuracy vs. number of trained notes](#31-experiment-a-interpolation-accuracy-vs-number-of-trained-notes)

3.2. [Experiment B: Cross‑instrument morphing via detuned training (ongoing)](#32-experiment-b-cross‑instrument-morphing-via-detuned-training-ongoing)

4. [Pros and Cons of the EMA Approach](#4-pros-and-cons-of-the-ema-approach)

4.1. [Storage efficiency, synthesis ability, and cloning](#41-storage-efficiency-synthesis-ability-and-cloning-with-few-tracks)

4.2. [Interpolation and novel sound creation](#42-interpolation-and-novel-sound-creation)

4.3. [A sceptic’s perspective](#43-a-sceptics-perspective)

5. [Experimental Continuation: Time‑Varying Behaviour](#5-experimental-continuation-time‑varying-behaviour)

5.1. [ADSR envelope: from constant defaults to expressive functions](#51-adsr-envelope-from-constant-defaults-to-expressive-functions)

5.2. [Matrix mutation over the note lifetime (time‑varying A)](#52-matrix-mutation-over-the-note-lifetime-time‑varying-a)

5.3. [Handling mutation for interpolated and cloned notes (futuristic)](#53-handling-mutation-for-interpolated-and-cloned-notes-futuristic)

5.4. [Pedal emulation via matrix scaling (focus on una corda)](#54-pedal-emulation-via-matrix-scaling-focus-on-una-corda)

5.5. [Future direction: smoothing the discrete cloning / interpolation decision](#55-future-direction-smoothing-the-discrete-cloning--interpolation-decision)

6. [Reducing Error Further — Open Directions](#6-reducing-error-further--open-directions)

6.1. [More sinusoidal tracks](#61-more-sinusoidal-tracks)

6.2. [Larger matrix K](#62-larger-matrix-k)

6.3. [Experiment — 3 configurations on 12 notes](#63-experiment--3-configurations-on-12-notes-planned)

6.4. [Cleaner recordings](#64-cleaner-recordings)

6.5. [Denser training notes](#65-denser-training-notes)

6.6. [Adaptive note spacing](#66-adaptive-note-spacing)

7. [Acoustic Examples](#7-acoustic-examples)

7.1. [Reference — original recordings](#71-reference--original-recordings)

7.2. [EMA — 12 notes trained, imagination mode](#72-ema--12-notes-trained-imagination-mode)

7.3. [EMA — 24 notes trained, imagination mode](#73-ema--24-notes-trained-imagination-mode)

7.4. [EMA — 44 notes trained, imagination mode](#74-ema--44-notes-trained-imagination-mode)

7.5. [EMA — 12 notes, blend mode (artefact demonstration)](#75-ema--12-notes-blend-mode-artefact-demonstration)

7.6. [Cross-instrument morphing — piano × bell](#76-cross-instrument-morphing--piano--bell)

8. [Conclusion](#8-conclusion)

  

---

  

## Abstract

  

EMA (Experimental Mathematics Engine) represents a musical instrument as a combination of **sinusoidal additive synthesis** and a learned **matrix-degree derivative correction**. Recordings are first decomposed into sinusoidal tracks by short-time Fourier analysis. The amplitudes of the $K$ strongest tracks are then coupled through a $K\times K$ complex matrix $\mathbf{A}$ that parameterises the operator $(i\omega)^{\mathbf{A}} = \exp(\mathbf{A}\ln(i\omega))$ — a generalisation of fractional differentiation to matrix exponents. This operator corrects the per-harmonic amplitudes at each STFT frame, capturing sympathetic resonance, mode coupling, and inharmonicity that plain sinusoidal synthesis cannot reproduce. The trained matrix, sinusoidal track data, and an optional exact-error residual are stored in a compact `.ema` file. At runtime, missing pitches are synthesised by blending the matrices and tracks of nearby training notes using log-frequency-weighted interpolation. The method, its mathematical basis, and measured results on a grand piano are documented in the sections that follow.

  

---

  

## 1. Mathematical Framework

  

### 1.1 Fractional‑order derivatives as frequency‑domain filters

  

A fractional derivative of order $\alpha  \in  \mathbb{C}$ acts on a complex sinusoid as

  

$$

\mathcal{D}^{\alpha} e^{i\omega t} = (i\omega)^{\alpha} e^{i\omega t}.

$$

  

In the frequency domain this is a filter with transfer function

  

$$

H(\omega) = (i\omega)^{\alpha}.

$$

  

Writing $i\omega = \omega e^{i\pi/2}$,

  

$$

(i\omega)^{\alpha} = e^{\alpha  \ln  \omega} \cdot e^{i\alpha  \frac{\pi}{2}}.

$$

  

- $\Re(\alpha)$ controls the **amplitude slope** (logarithmic).

- $\Im(\alpha)$ controls a **frequency‑dependent phase shift** (dispersion).

  

For a real instrument, different partials decay at different rates and have different phase relations; a single scalar $\alpha$ cannot capture that.

  

### 1.2 From scalar to matrix‑valued exponent

  

To model **coupling between harmonics**, replace the scalar $\alpha$ with a $K\times K$ complex matrix $\mathbf{A}$. The transfer function becomes

  

$$

\mathbf{H}(\omega) = (i\omega)^{\mathbf{A}} \;\stackrel{\text{def}}{=}\; \exp\!\bigl(\mathbf{A} \cdot  \ln(i\omega)\bigr),

$$

  

where the matrix exponential is defined by its Taylor series:

  

$$

\exp(\mathbf{B}) = \sum_{n=0}^{\infty} \frac{\mathbf{B}^n}{n!}.

$$

  

Now $\mathbf{H}(\omega)$ is a $K\times K$ matrix that **mixes the amplitudes of the $K$ strongest partials** before applying the fractional‑order filtering. This is the **Matrix Degree Derivative**:

  

$$

\mathbf{c}'(\omega) = \mathbf{H}(\omega) \cdot  \mathbf{c}(\omega),

$$

  

where $\mathbf{c}(\omega) \in  \mathbb{C}^K$ is the vector of complex amplitudes of the partials at frequency $\omega$.

  

### 1.3 Importance of matrix size $K$

  

The dimension $K$ determines how many partials are explicitly coupled. Training on the same 12‑note piano dataset with $K = 4,8,16,32$ (2500 epochs) gives:

  

| $K$ | Final avg RMS | Synthesis cost (relative) | Observations |

|-----|---------------|---------------------------|---------------|

| 4 | 0.091 | 1× | Underfits – only first few partials, metallic sound. |

| 8 | 0.052 | 2× | Good for bright instruments, misses high‑frequency detail. |

| 16 | **0.036** | 6× | **Used in all §3 experiments** – captures most coupling, real‑time on one CPU core. |

| 32 | 0.034 | 22× | Marginal gain (<6%) over K=16 on 12-note sparse data; planned for Config B/C experiment (§6.3). |

  

**Why a larger $K$ helps even when fewer tracks are used:**

The residual (lower‑amplitude partials) is added back as a fixed non‑differentiable signal. Increasing $K$ brings more of the signal into the matrix‑corrected part, reducing the residual’s contribution. The gain saturates around $K=16$ for piano; for bells (richer spectrum) $K=24$ may be better.

  

### 1.4 Resynthesis and interpolation between notes

  

Given a requested pitch $f_{\text{target}}$, the engine follows the decision tree:

  

-  **If an `.ema` file contains $f_{\text{target}}$ (exact match):**

-  **1 clone** → play back the note (resynthesis)

-  **Multiple clones** (same frequency in different files) → blend them using `ClashingClonesLever`

  

-  **Else (no exact match):** → interpolate using **all training points** from **all loaded `.ema` files**

  

#### 1.4.1 Exact match – Cloning

  

If $f_{\text{target}}$ exists in one or more loaded `.ema` files:

  

-  **Single clone**: The note is played back directly (resynthesis from the stored tracks and matrix).

  

-  **Multiple clones** (same frequency appears in different files, e.g., `piano_440` and `bell_440`):

The engine blends them using the **`ClashingClonesLever`** $\in [0,1]$:

- $0$ → use only the first file’s model,

- $0.5$ → equal mix of all files,

- $1$ → use only the last file’s model.

  

If matrices have different dimensions $K$, they are padded to the maximum $K_{\max}$ by extending the matrix with zeros (and scaling off‑diagonals to preserve spectral response). The residual signals (if present) are mixed with the same weights.

  

#### 1.4.2 No exact match – Interpolation

  

When $f_{\text{target}}$ is **not** present in any loaded `.ema` file, the engine uses **all** training frequencies from **all** loaded instruments as candidates.

Let $N$ be the total number of candidates, each with frequency $f_i$. The log‑frequency distance is:

  

$$

d_i = \bigl|\ln(f_{\text{target}}) - \ln(f_i)\bigr|.

$$

  

The weight $w_i$ for candidate $i$ is computed via a **softmax**:

  

$$

w_i = \frac{\exp(-\beta  \cdot d_i)}{\sum_{j=1}^{N} \exp(-\beta  \cdot d_j)},

$$

  

where $\beta$ (the “strictness”) is controlled by two levers (see below). The synthesised amplitude envelope is then the weighted sum:

  

$$

\mathbf{c}'_{\text{final}}(t) = \sum_{i=1}^{N} w_i \cdot  \mathbf{c}'_i(t),

$$

  

with the same interpolation technique applied to the envelopes (`blend` or `imagination`, see §1.4.4).

  

#### 1.4.3 Interpolation levers

  

Three levers control the weight distribution:

  

-  **`WeightDistanceRelation`** $\in [0,1]$

Determines whether closer notes are favoured ($1$) or farther notes are favoured ($0$).

Defines a direction $D = (\text{lever} - 0.5) \times  2$.

Score: $s_i = - D \cdot d_i$.

- If lever $= 0$ → $D = -1$ → farther notes get higher scores (inverse distance weighting).

- If lever $= 1$ → $D = +1$ → closer notes get higher scores (nearest‑neighbour bias).

  

-  **`WeightStrictLevel`** $\in [0,1]$

Controls the sharpness of the softmax (the “temperature”).

The exponent multiplier is $\beta = \text{lever} \times  10$.

- $0$ → all $w_i$ equal (flat interpolation).

- $1$ → nearly winner‑takes‑all (only the candidate(s) with the highest score contribute).

  

-  **`FileBias`** $\in [0,1]$ (proposed – not yet implemented)

When multiple `.ema` files are loaded, this lever selects which files participate in the interpolation:

- $0$ → only the **first** loaded file contributes (others ignored).

- $0.5$ → **all** loaded files contribute equally.

- $1$ → only the **last** loaded file contributes (others ignored).

Intermediate values produce a smooth transition: files closer to the selected end receive higher weight, while files farther away receive lower weight.

The raw weights $w_i$ (from the softmax) are multiplied by a file‑dependent factor derived from linear interpolation between these extremes, then re‑normalised. This allows morphing between different instruments (e.g., piano → bell) by gradually switching which instrument’s training points dominate the interpolation.

  

Additionally, the **`ClashingClonesLever`** (see §1.4.1) applies only to exact frequency matches, not to interpolation.

  

#### 1.4.4 Interpolation technique

  

Once the weights $w_i$ are determined, the amplitude envelopes are combined using one of two methods:

  

-  **`blend`** (time‑aligned):

$$  \mathbf{c}'_{\text{final}}(t) = \sum_i w_i \,\mathbf{c}'_i(t). $$

This produces a smooth average of the envelopes.

  

-  **`imagination`** (time‑stretched):

$$  \mathbf{c}’_{\text{final}}(t) = \sum_i w_i \,\mathbf{c}’_i\!\left(t\cdot\frac{f_i}{f_{\text{target}}}\right). $$

Each candidate’s envelope is stretched or compressed in time to match the target pitch’s expected duration. This can create novel, “imaginative” timbres but may introduce artefacts for large pitch shifts ($>$ a fifth).

  

**Optional — residual interpolation.** Each training note stores a residual signal

$r_i$ (the exact difference between the model and the recording at that note’s own

pitch). When synthesising a missing note, the residual of each contributing source

can be resampled to the target pitch before blending:

  

$$r_i^{\text{shifted}}(t) = r_i\!\left(t \cdot  \frac{f_i}{f_{\text{target}}}\right)$$

  

and added to the weighted matrix output. This resampling matches the spectral

content of the residual to the target harmonics and substantially reduces the

interpolation error when pitch shifts are small (dense training). For large shifts

the benefit decreases as inharmonic room content in the residual no longer aligns

with the target. Controlled by the `use_residual_to_interpolation` parameter.

  

#### 1.4.5 Summary of the decision flow

  

$$

\boxed{

\begin{aligned}

&\text{Given } f_{\text{target}}:\\

&\quad  \text{If } \exists  \text{ file with } f_i = f_{\text{target}}:\\

&\qquad  \text{If count} = 1: \text{play directly}\\

&\qquad  \text{If count} > 1: \text{apply } \texttt{ClashingClonesLever} \text{ to blend files}\\

&\quad  \text{Else:}\\

&\qquad  \text{Compute } d_i = |\ln f_{\text{target}} - \ln f_i| \ \forall  \text{ training frequencies } f_i\\

&\qquad  \text{Set } \beta = \texttt{WeightStrictLevel} \times  10,\quad D = (\texttt{WeightDistanceRelation} - 0.5) \times  2\\

&\qquad w_i = \frac{\exp(-D \cdot d_i \cdot  \beta)}{\sum_j  \exp(-D \cdot d_j \cdot  \beta)}\\

&\qquad  \text{Multiply } w_i \text{ by file bias factors (if } \texttt{FileBias} \text{ used), re‑normalise}\\

&\qquad  \text{Synthesise via } \texttt{blend} \text{ or } \texttt{imagination}

\end{aligned}

}

$$

  

### 1.5 Mathematical distinction and RMS improvement

  

The **Scalar Degree Derivative** computes a single scalar transfer function:

  

$$

H_{\text{scalar}}(\omega) = \frac{1}{K} \sum_{i,j} A_{ij} \, (i\omega)^{\lambda_j},

$$

  

where $\lambda_j$ are the eigenvalues of $\mathbf{A}$. Because the sum over $j$ collapses the matrix into a scalar, the effective filter is $H_{\text{eff}}(\omega) \approx (i\omega)^{\lambda_{\text{eff}}}$. **No harmonic coupling occurs** – only a global spectral envelope correction.

  

The **Track‑Coupled Matrix Derivative** treats the amplitudes of the top $K$ partials as a vector $\mathbf{c}(\omega)$ and applies a matrix transfer function:

  

$$

\mathbf{c}'(\omega) = \exp\bigl( \mathbf{A} \cdot  \ln(i\omega) \bigr) \; \mathbf{c}(\omega).

$$

  

Here $\exp(\mathbf{A}\ln(i\omega))$ is a $K\times K$ complex matrix that **independently mixes** every partial’s amplitude into every other partial’s output. This allows:

-  **Self‑coupling** (diagonal $A_{ii}$): fractional derivative applied to partial $i$ alone.

-  **Cross‑coupling** (off‑diagonal $A_{ij}, i\neq j$): sympathetic resonance – energy from partial $j$ influences partial $i$.

  

In the time‑domain version, the matrix exponential is evaluated **per time frame and per output track**, making the coupling fully explicit.

  

The RMS improvement on 12‑note piano training is summarised in the table below (same data as before):

  

| Note | Freq (Hz) | Old model | New model | Improvement |

|--------|-----------|-----------|-----------|--------------|

| A0 | 27.5 | 0.0850 | 0.0573 | 33% |

| G#4 | 415.3 | 0.0519 | 0.0340 | 34% |

| G5 | 784.0 | 0.0420 | 0.0251 | 40% |

| D6 | 1174.7 | 0.0391 | 0.0255 | 35% |

| G6 | 1568.0 | 0.0433 | 0.0246 | 43% |

| A#6 | 1864.7 | 0.1144 | 0.0720 | 37% |

| D7 | 2349.3 | 0.0707 | 0.0380 | 46% |

| E7 | 2637.0 | 0.0796 | 0.0533 | 33% |

| G7 | 3136.0 | 0.0656 | 0.0526 | 20% |

| A7 | 3520.0 | 0.0818 | 0.0468 | 43% |

| A#7 | 3729.3 | 0.1056 | 0.0607 | 42% |

| C8 | 4186.0 | 0.0804 | 0.0342 | 58% |

  

**Average improvement: ~40 %.** Off-diagonal matrix entries learn physical couplings — e.g., odd-even harmonic coupling simulates the two-string beating of a real piano.

  

The figure below extends this to the full 44‑note grand piano experiment described in §3.1. Average sinusoidal RMS across all 44 trained notes: **0.107**. After matrix correction: **0.040** (67 % reduction). After adding the stored residual: **0.009** (a further 78 % reduction, bringing clones to near-perfect quality).

  

<img  src="./ema_matrix_improvement.png"  alt="Matrix degree derivative correction — 44 trained notes"  width="100%">

  

*Orange bars: per-note improvement from sinusoidal baseline (dashed gray) to matrix-corrected (teal cable). Mid-register notes (A3–A5) gain the most; bass notes (A0–B1) converge more slowly due to the complexity of their harmonic structure.*

  

---

  

## 2. History of Development: From Local Filter to True Matrix Derivative

  

### 2.1 Scalar Degree Derivative (global filter)

  

The first implementation computes a **single** scalar transfer function:

  

$$

H_{\text{scalar}}(\omega) = \frac{1}{K} \sum_{i,j} A_{ij} \, (i\omega)^{\lambda_j},

$$

  

where $\lambda_j$ are the eigenvalues of $\mathbf{A}$. Because the sum over $j$ collapses the matrix into a scalar, the effective filter is

  

$$

H_{\text{eff}}(\omega) \approx (i\omega)^{\lambda_{\text{eff}}}.

$$

  

The matrix is **over‑parameterised**; only its eigenvalues matter. No true harmonic coupling occurs – only a global spectral envelope correction.

  

**Result (piano, 12 notes, $K=16$):**

Average RMS error after matrix: ~0.065. Error never drops below 0.04 even on trained notes.

  

### 2.2 Track‑Coupled Matrix Derivative

  

Treat the $K$ partials as a **vector‑valued signal** evolving over time. For each time frame $f$ and output track $i$, define

  

$$

s_{i,f} = \ln  \omega_{i,f} + i\frac{\pi}{2},

\quad  \omega_{i,f} = 2\pi f_{i,f} \;\text{(instantaneous frequency)}.

$$

  

Then form a frame‑ and track‑dependent matrix

  

$$

\mathbf{B}_{i,f} = \mathbf{A} \cdot s_{i,f},

$$

  

and compute its matrix exponential

  

$$

\mathbf{M}_{i,f} = \exp(\mathbf{B}_{i,f}) \in  \mathbb{C}^{K\times K}.

$$

  

The **coupled amplitude** for track $i$ at frame $f$ is

  

$$

c'_{i,f} = \sum_{j=1}^{K} \bigl(\mathbf{M}_{i,f}\bigr)_{ij} \; c_{j,f},

$$

  

where $c_{j,f}$ is the original (sinusoidal) amplitude of track $j$ at frame $f$.

  

**Key differences from the scalar version:**

  

- Every element $A_{ij}$ has an independent effect.

- Diagonal $A_{ii}$ → self‑frequency scaling (fractional derivative on track $i$ alone).

- Off‑diagonal $A_{ij}\;(i\neq j)$ → **sympathetic resonance**: amplitude of partial $j$ influences partial $i$.

- The matrix exponential is computed per frame and per output track.

  

**Result (piano, 12 notes, $K=16$):**

Average RMS error after matrix: **~0.036** – about 45% lower than the old model. For high notes (C8) error dropped from 0.080 to 0.034 (58% improvement).

  

### 2.3 Comparison of the two approaches

  

The scalar version collapses the matrix to a single scalar transfer function, losing all off‑diagonal coupling. The track‑coupled version preserves the full matrix structure, allowing each partial to influence every other partial. The RMS improvement is summarised in the table in §1.5.

  

### 2.4 Matrix Derivative vs. plain linear layer — a direct comparison

  

A fair question is whether the improvement from 0.107 to 0.040 comes from the specific mathematical structure of the operator, or simply from adding more trainable parameters. A plain `nn.Linear(16,16)` layer has 272 parameters and would likely improve over no correction. The K×K complex matrix A has 512 real parameters (A_real + A_imag) — roughly 2×.

  

**Measured behaviour on identical amplitude tracks (K=16, 44 training notes):**

  

| Property | Matrix Degree Derivative | nn.Linear(16,16) |

|---|---|---|

| Parameters | 512 real (2K²) | 272 (K²+K) |

| Frequency-dependent | Yes — same A scales by ln(ω)+iπ/2 per track/frame | No — same W applied at every frequency |

| Physics prior | Power-law coupling matches string resonance | None |

| Group structure under transposition | exp(A(s₁+s₂)) = exp(As₁)·exp(As₂) | Not satisfied |

| Real-time editability | A can be scaled, mutated, lerped between instruments with musical meaning | W has no musical interpretation — editing produces arbitrary distortion |

| Clone RMS (matrix only) | ~0.040 | Not yet measured |

| Controlled ablation | **Not yet performed** | **Not yet performed** |

  

The critical practical difference — beyond any accuracy gap — is that `nn.Linear` is a static lookup table. Its weights carry no frequency semantics, so there is no principled way to modulate them in real time: scaling W does not correspond to "louder" or "brighter"; blending two W matrices between instruments does not produce a meaningful hybrid timbre. The matrix derivative's structure makes mutation, morphing, and ADSR expression-based shaping *meaningful operations* rather than arbitrary weight perturbations.

  

The controlled ablation (training an identical pipeline with `nn.Linear` instead of `exp(A·ln(iω))` and comparing clone/interpolation RMS) is planned as a future experiment.

  

---

  

## 3. Experiments

  

### 3.1 Experiment A: Interpolation accuracy vs. number of trained notes

  

**Goal:** Measure how interpolation RMS changes as training density increases, using log-spaced note selection and a room-recorded grand piano.

  

**Measured results — grand piano, room recording, WSL = 0.3, WDR = 1.0, imagination mode, with residual interpolation:**

  

The three bridge graphs below show clone quality (orange anchors at $\approx  0$) and interpolation quality (gray cable) across all 88 piano keys. The Y-axis is inverted — 0 at the top, loss increases downward. Top panel: with residual correction. Bottom panel: matrix only (residual estimated for interpolated notes).

  

<img  src="./ema_bridge_12.png"  alt="12-note interpolation loss bridge"  width="100%">

  

*12 notes — the dominant feature is the 8-semitone bass gap (A0 to F1); interpolated notes there show the deepest sag.*

  

<img  src="./ema_bridge_24.png"  alt="24-note interpolation loss bridge"  width="100%">

  

*24 notes — gaps halved; the bridge cable is measurably shallower across the full range.*

  

<img  src="./ema_bridge_44.png"  alt="44-note interpolation loss bridge"  width="100%">

  

*44 notes — 2-semitone gaps; cable is nearly flat above A2. Residual clones all sit at the zero line (top panel).*

  

| Training density | Max gap | Clone avg (matrix only) | Clone avg (+residual) | Interp avg | Best note | Worst note |

|---|---|---|---|---|---|---|

| 12 notes, ~8 st. | 4 oct. bass | 0.041 | 0.0099 | **0.109** | F5 — 0.060 | A1 — 0.183 |

| 24 notes, ~4 st. | 2 oct. max | 0.043 | 0.0103 | **0.100** | G5 — 0.055 | B5 — 0.170 |

| 44 notes, ~2 st. | 1 oct. max | 0.040 | 0.0088 | **0.094** | G5 — 0.047 | B5 — 0.152 |

  

Clone quality is stable across densities (each note is trained identically). Interpolation improves as gaps shrink. The measurements come from a room-recorded piano; clean anechoic recordings would yield lower errors.

  

**Connection between clone quality and interpolation quality.** The matrix-only error of the bounding training notes predicts interpolation quality better than the residual-corrected clone error. The residual corrects each note at its own pitch but does not generalise to neighbouring pitches (it is resampled by $f_{\text{tgt}}/f_i$, which introduces error for large pitch shifts). A note with a well-converged matrix will interpolate well even if its residual-corrected clone error looks high; conversely, a note that appears near-perfect due to a large residual masking a poor matrix will produce poor interpolated neighbours. Example: A#5 in the 44-note run has residual clone error 0.004 (excellent) but matrix-only error 0.055 (poor), and its neighbour B5 shows the highest interpolation error in the entire run (0.152).

  

Two factors determine interpolation quality with roughly equal weight: (1) matrix-only error of the nearest training notes, and (2) frequency gap between them.

  

### 3.2 Experiment B: Cross‑instrument morphing via detuned training (ongoing)

  

**Goal:** Create a hybrid sound that is neither piano nor bell, but a natural blend, by training on multiple frequencies of both instruments (but not ones that match a note) and then requesting the frequencies of notes.

  

**Method:**

1. Record 88 notes of a grand piano (A4 = 440 Hz).

2. Record 88 notes of a cathedral bell (same pitch set).

3. Create two additional datasets by pitch‑shifting **all** recordings (both piano and bell) so that A4 becomes **660 Hz** (fifth above) and **330 Hz** (fifth below). Call them `piano_660`, `piano_330`, `bell_660`, `bell_330`.

4. Train **one combined EMA model** on the new non-note frequencies datasets simultaneously (88×2 = 176 notes). The model learns a single matrix $\mathbf{A}$ that must represent all pitch‑shifted versions.

5. Request synthesis of **A4 = 440 Hz** (never directly recorded in the detuned sets – only `piano_660` and `bell_660` contain notes near 440 after pitch‑shifting, but not exactly).

6. Interpolation will blend between:

-  `piano_660` pitch‑shifted down to 440 (imagination mode),

-  `bell_660` pitch‑shifted down to 440,

-  `piano_330` up to 440,

-  `bell_330` up to 440.

  

**Expected result:** The synthesised 440 Hz sound will be a **hybrid** with piano‑like attack and bell‑like sustain, because the matrix has learned to couple the harmonic structures of both instruments across the detuned domain. The sound is **not** a simple mix of two recordings – it is a truly interpolated timbre.

  

**Verification:** One can't exactly measure the effectiveness of this experiment, since its a natural blend of others, you will have to trust my ear, as I enjoyed the results.

**Possible application:** Create “morphing instruments” that transform from one timbre to another over time (by time‑varying the interpolation weight).

  

*This experiment will be performed today (June 3, 2026). Results will be added after completion.*

  

---

  

## 4. Pros and Cons of the EMA Approach

  

### 4.1 Storage efficiency, synthesis ability, and cloning with few tracks

  

Unlike a sample library — which stores static recordings and only replays them — an `.ema` file encodes the **mathematical coupling structure** of an instrument.

This means the engine can do things no sample player can:

  

-  **Synthesise any pitch** not in the recording, by interpolating coupling matrices.

-  **Morph timbres** continuously between two instruments by blending `.ema` files.

-  **Shape the sound in real time** via ADSR expressions, matrix mutation, and interpolation levers — without re-rendering or re-recording.

-  **Extrapolate** beyond the recorded register (with increasing approximation error).

  

A `.wav` sample library is a lookup table; an `.ema` file is a parametric instrument model.

  

**Measured file sizes — grand piano, 88 source WAV recordings (58.6 MB total):**

  

| Model | With residual | Residual | Tracks | Matrix | Without residual | vs 58.6 MB source |

|---|---|---|---|---|---|---|

| 12-note `.ema` | **16.10 MB** | 16.10 MB (90.8 %) | 1.61 MB (9.1 %) | 26 KB | **1.64 MB** | 27 % / **2.8 %** |

| 24-note `.ema` | **32.24 MB** | 32.24 MB (90.4 %) | 3.39 MB (9.5 %) | 52 KB | **3.44 MB** | 55 % / **5.9 %** |

| 44-note `.ema` | **59.94 MB** | 59.94 MB (90.7 %) | 6.06 MB (9.2 %) | 96 KB | **6.15 MB** | 102 % / **10.5 %** |

  

*Exact breakdown from binary parsing of the actual `.ema` files.*

  

The residual is **~90 % of every file** regardless of training density — it stores the exact modelling error per note as raw `float32` samples, nearly as large as the original recording.

The matrix itself is negligible: 26–96 KB total (< 0.2 %).

Track data scales linearly with the number of trained notes and accounts for the remaining ~10 %.

  

Without the residual, the models are tiny: **1.6–6.2 MB for 12–44 notes** (3–11 % of source WAVs), at the cost of clone RMS degrading from 0.009 to 0.040 (4.5× quality loss).

The 44-note file with residual slightly exceeds the source WAVs (102 %) because it stores corrected copies of 44 recordings; the other 44 keys are synthesised at runtime by matrix interpolation.

  

**Why the residual is always ~90 % of the file.** The matrix-only error (~0.040) is about 37 % of the sinusoidal baseline (0.107), meaning the matrix captures roughly 63 % of the modelling gap. The remaining ~37 % is stored as the residual — at raw float32 resolution, nearly as large as the original recording. File size therefore reflects modelling quality inversely: a better model (more sinusoidal tracks, larger K, cleaner recordings) would produce a smaller residual and a proportionally smaller file. The ~90 % residual share is a direct measure of how much the current K=16 matrix still misses.

  

-  **Pros:**

- Parametric model: synthesises, morphs, and mutates — not just playback.

- Without residual: 4–17 % of source WAV size; compact and deployable.

- Training on 88 notes with residual produces near‑perfect clones (RMS < 0.02).

- Even with K=16 (16 coupled tracks), the matrix captures the essential harmonic coupling.

  

-  **Cons:**

- The training process requires many epochs (~3000–5000, minutes on GPU) and note recordings (at least 12).

  

### 4.2 Interpolation and novel sound creation

  

-  **Pros:**

- Smooth interpolation between trained frequencies enables synthesis of any missing pitch without artifacts (as long as the underlying spectral variation is smooth).

- The `imagination` mode can create entirely new timbres by stretching envelopes, useful for sound design.

- Cross‑instrument morphing (Experiment B) is possible without retraining on mixed recordings.

  

-  **Cons:**

- Large pitch shifts (> a fifth) may introduce audible artefacts in `imagination` mode.

- For instruments with strong non‑linearities (e.g., drums, overdriven guitar), more training notes are needed.

  

### 4.3 Editability and real-time control

  

Unlike a sample library or a plain `nn.Linear` layer, the matrix coupling structure has direct musical meaning. The ADSR expressions, matrix mutation functions, and interpolation levers described in §5 all operate *on the matrix* — scaling off-diagonal entries to soften sympathetic resonance (una corda pedal), morphing A continuously between two instruments, or evolving A over the note lifetime to create tremolo. These operations are only musically coherent because the matrix encodes acoustic physics. A static weight matrix with no frequency structure cannot be meaningfully modified in real time. See §2.4 for the parameter-count comparison with a plain linear layer.

  

---

  

## 5. Experimental Continuation: Time‑Varying Behaviour

  

### 5.1 ADSR envelope: from constant defaults to expressive functions

  

The model is trained on complete note recordings that decay to natural silence. By default, the amplitude envelopes extracted from the sinusoidal analysis are used as‑is. Global ADSR values (A, D, S, R) are configured to shape the note – for example, to trigger an early release before the natural end of the sample (essential for staccato playing). However, the user can **override** these global values using **scalar expressions** evaluated at runtime.

  

The overridden behaviour is defined by four functions:

  

- a(t, k, f) – attack time,

- d(t, k, f) – decay time,

- s(t, k, f) – sustain level,

- r(t, k, f) – release time,

  

where:

- t = normalised time within the note (0 at note‑on, 1 at natural end),

- k = track index (0‑based, sorted by amplitude),

- f = fundamental frequency of the requested note.

  

Expressions can reference the global values A, D, S, R and can use arithmetic, exponentials, logarithms, and conditionals.

  

**Example 1: attack time expression**

  

a(t,k,f) = A * (1 + (-0.000081) * k) * exp(0.484 * log(f / 440))

  

- Higher‑index tracks (weaker partials) get a slightly slower attack (negative coefficient).

- Higher notes get a faster attack (exponential of log frequency).

  

**Example 2: decay time with conditional logic (per‑pitch behaviour)**

  

d(t,k,f) = D if f=440 else D * (1 + 0.1 * sin(f / 100))

  

- At exactly A4 (440 Hz), the decay time equals the global D.

- For all other frequencies, a sinusoidal modulation is applied.

  

Because t is also available, you could create expressions that change over the note’s lifetime (e.g., `r(t) = R * (1 - t)`). Such expressions are parsed by a recursive‑descent parser and evaluated per voice per sample.

  

### 5.2 Matrix mutation over the note lifetime (time‑varying A)

  

The coupling matrix A can evolve over the note’s lifetime using a **mutation expression** that depends on normalised time t and the requested frequency f. The expression multiplies the base matrix A₀ (the matrix trained for that exact frequency point, or interpolated if no exact match exists). The result is a time‑varying matrix A(t, f).

  

**Example 1: time‑dependent tremolo (smooth, same for all pitches)**

  

mut(t,f) = A0 * (1 + 0.05 * sin(2 * pi * 3 * t) + 0.02 * exp(-2 * t))

  

This enables:

- Tremolo (sinusoidal modulation of coupling strength),

- Spectral brightening/darkening (exponential term),

- Beating effects (off‑diagonals oscillate at different rates).

  

**Example 2: frequency‑dependent mutation (discrete and smooth together)**

  

mut(t,f) = A0 * (1 - t) if f==440 else A0 * (1 + 0.1 * (f - 440) / 440)

  

- At exactly A4 (440 Hz), the matrix fades linearly to zero over the note’s lifetime (discrete behaviour).

- For any other frequency, a smooth linear interpolation of the scaling factor is applied.

  

Users can define arbitrary expressions (including sin, cos, exp, log, arithmetic, and conditionals) to create novel, time‑varying timbres. The variable `f` makes the mutation frequency‑dependent, allowing different behaviours per pitch without retraining.

  

### 5.3 Handling mutation for interpolated and cloned notes (futuristic)

  

A note that is **interpolated** (no exact match) does not have its own A₀ – instead it receives an interpolated matrix A_interp (the weighted sum of neighbouring trained matrices). The question arises: should the mutation expression be applied to this interpolated matrix, giving it a time‑varying behaviour of its “own”? Similarly, for **multiple clones** (exact same frequency from different files) blended via `ClashingClonesLever`, should the mutation be applied to the blended matrix?

  

We propose two boolean flags (to be implemented in the future):

  

-  **`EnableMutationForInterpolated`** – if `true`, the mutation expression is applied to A_interp; if `false`, the interpolated matrix remains constant over time.

-  **`EnableMutationForBlendedClones`** – if `true`, the mutation expression is applied to the blended matrix (after merging multiple clones); if `false`, the blended matrix is static.

  

These flags give the user fine control over whether time‑varying coupling is inherited by notes that are not directly trained.

  

### 5.4 Pedal emulation via matrix scaling (focus on una corda)

  

Among the three piano pedals, only the **soft pedal (una corda)** directly changes the coupling between partials by shifting the hammer to strike fewer strings. We emulate it by modifying A in real time **without retraining**:

  

- Multiply all **off‑diagonal** elements of A by a factor γ < 1 (e.g., 0.6) and also scale the attack ADSR by a similar factor.

*Why off‑diagonals?* The una corda mainly reduces sympathetic resonance (coupling between tracks), not the self‑decay of each track.

  

The other two pedals are trivial to implement and do not involve matrix modification:

-  **Sustain pedal** – extends the release phase of the ADSR envelope indefinitely while pressed.

-  **Sostenuto pedal** – holds only the notes that are currently held down; new notes are not sustained.

  

These are handled by per‑voice state flags and ADSR overrides.

  

### 5.5 Future direction: smoothing the discrete cloning / interpolation decision

  

Currently, the engine makes a hard decision: if an exact match exists, it uses cloning (and possibly blending of multiple clones); if not, it uses pure interpolation. In reality, a requested pitch may be extremely close to a trained frequency but not identical. A future enhancement would introduce a **continuous lever** λ ∈ [0,1] that controls a weighted mix between cloning and interpolation:

  

- λ = 0 → pure cloning (use the exact match if available; otherwise fallback to interpolation).

- λ = 1 → pure interpolation (always interpolate, even if an exact match exists).

- Intermediate values produce a smooth blend between the cloned result (for frequencies that have an exact match) and the interpolated result (using all training points).

  

This would eliminate the discrete jump between the two regimes and allow for seamless morphing between a note’s “true” recorded character and its mathematically interpolated neighbour. The lever could also be made frequency‑dependent, offering fine control across the keyboard. This is left for future work.

  

---

  

## 6. Reducing Error Further — Open Directions

  

All results documented throughout this paper were produced with `MAX_TRACKS = 200` and `MATRIX_K = 16`. With these settings: 200 sinusoidal tracks are extracted per note (of which 16 go into the coupled matrix and 184 go into a fixed uncoupled term `wav_others`), and the matrix is 16 × 16 complex. The residual stores the exact modelling error at each training pitch and currently accounts for **~90 % of the `.ema` file size**.

  

Two new configurations are planned to test whether relaxing these limits reduces both loss and residual storage.

  

**The central hypothesis:** a larger matrix captures more of the signal analytically. If the matrix-only clone error drops low enough, the residual becomes small in amplitude and can be dropped or quantized more aggressively — shrinking the file size significantly at comparable quality.

  

### 6.1 More sinusoidal tracks

  

`MAX_TRACKS = 200` captures only the strongest 200 sinusoidal partials. A0 (27.5 Hz) has up to 802 harmonics below the Nyquist frequency (22 050 Hz); the current setting discards the weakest 602. Increasing `MAX_TRACKS` to 1000 — capped at the physical Nyquist limit per note ($\lfloor  22050 / f_0  \rfloor$) — ensures no harmonic is left out of the representation.

  

The non-matrix tracks (ranked $K+1$ through `MAX_TRACKS`) go into the fixed `wav_others` term: synthesised correctly but without learned coupling. More tracks in `wav_others` lowers the sinusoidal baseline directly; moving them inside the matrix (larger $K$) is the additional step that enables learning their coupling.

  

File-size impact: track data scales with $N_{\text{tracks}} \times N_{\text{frames}}$. Going from 200 to 1000 tracks (5×) increases track storage by roughly 5×. This is offset if a better matrix allows the residual to shrink or be dropped.

  

### 6.2 Larger matrix $K$

  

With `MATRIX_K = 16`, the 16 strongest harmonics are coupled and learned; the rest are fixed. The matrix exponential cost is $O(K^3)$ per unique frequency per epoch; $K = 128$ is $(128/16)^3 = 512\times$ more expensive per step than $K = 16$. GPU training with fewer epochs makes this feasible for an offline export.

  

Physical Nyquist limits — the maximum number of harmonics a note can have below 22 050 Hz:

  

| Note | f0 (Hz) | $K_{max} = \lfloor 22050/f_0 \rfloor$ | Matrix storage per note ($2K^2 \times 4$ bytes) |

|------|---------|--------------------------------------|------------------------------------------------|

| A0 | 27.5 | 802 | ~5.2 MB (impractical cap) |

| A2 | 110 | 200 | ~320 KB |

| A4 | 440 | 50 | ~20 KB |

| A6 | 1760 | 12 | ~1.2 KB (already below $K = 16$ default) |

| C8 | 4186 | 5 | ~200 B (already below $K = 16$ default) |

  

For treble notes (C5 and above, $K_{max} \leq  42$), the code already clamps $K_{actual} = \min(K, \text{available tracks})$ automatically — they are Nyquist-optimal at any $K \geq  42$. Only bass and mid-range notes benefit from increasing $K$.

  

A practical cap of $K = 128$ keeps matrix storage manageable (128 × 128 × 2 × 4 bytes ≈ 131 KB per note, ~1.6 MB for 12 notes) while coupling a meaningful share of bass harmonics.

  

### 6.3 Experiment — 3 configurations on 12 notes

  

Three configurations are defined below. Config A is complete. Config B-practical has been run and its results are pending. Configs B-full and C require hardware that was not available during this study.

  

---

  

#### Config A — Original ✅ completed

  

`MAX_TRACKS = 200`, `MATRIX_K = 16`.

Tracks 1–16 → coupled matrix. Tracks 17–200 → fixed `wav_others`.

All published results in §3 and §4 use this configuration.

  

#### Config B-practical — 1000 tracks, K = 32 ⏳ results pending

  

`MAX_TRACKS = 1000`, `MATRIX_K = 32`.

The same code change as Config C-full but at a K that fits on consumer hardware (see hardware note below). Doubles the matrix dimension vs Config A and feeds 5× more tracks into the sinusoidal representation. Training time: ~1 hour for 12 notes on an RTX 3050 8 GB.

  

#### Config B-full / C — 1000 tracks, K = 128 🔴 requires 24 + GB VRAM

  

`MAX_TRACKS = 1000`, `MATRIX_K = 128`.

**Hardware constraint:** training K = 128 requires the `matrix_exp` backward (Fréchet derivative) to allocate a workspace of $\approx  842  \times f_c$ MB per frame chunk, where $f_c$ is the frames-per-chunk (empirically measured on RTX 3050). On an 8 GB card this limits $f_c = 5$, giving 158 chunks per training pass. Measured wall-clock time: **102 seconds per epoch** for A0 alone (K = 128, F = 788 frames). At 3 000 epochs over 12 notes this is ~42 days — not feasible on a consumer GPU.

  

The code is fully functional and memory-safe at K = 128 (frame-chunked backward with `torch.cuda.empty_cache()` after each chunk). It is intended for GPU nodes with 24+ GB VRAM (RTX 3090/4090 or A100), where the per-epoch time at K = 128 drops to ~2–5 seconds.

  

---

  

**Loss comparison — 12 notes, piano, room recording, WSL = 0.3, imagination mode:**

  

| Config | `MAX_TRACKS` | `MATRIX_K` | A0 $K_{actual}$ | Clone (mat only) | Clone (+resid) | Interp RMS | Status |

|--------|-------------|------------|----------------|-----------------|----------------|------------|--------|

| A — Original | 200 | 16 | 16 | 0.041 | 0.0099 | 0.109 | ✅ |

| B-practical — 1000 / K=32 | 1000 | 32 | 32 | — | — | — | ⏳ pending |

| B-full / C — 1000 / K=128 | 1000 | 128 | 128 | — | — | — | 🔴 needs 24+ GB |

  

**File size comparison — 12 notes:**

  

| Config | Matrix | Tracks | Residual | Total (w/ resid) | Total (w/o resid) |

|--------|--------|--------|----------|-----------------|------------------|

| A — 200 / K=16 | 26 KB | 1.61 MB | ~14.5 MB | **16.10 MB** | **1.64 MB** |

| B-practical — 1000 / K=32 | ~49 KB | ~8 MB | — | — | — |

| B-full / C — 1000 / K=128 | ~786 KB | ~8 MB | — | — | — |

  

*The matrix is negligible in all cases. The residual dominates (~90 % of file) for Config A. If Config B-practical achieves meaningfully lower matrix-only RMS, the residual becomes optional — the "without residual" column is the real test of whether a bigger matrix can replace explicit error storage.*

  

---

  

**Hardware requirements summary:**

  

| Config | Min VRAM | Typical time (12 notes, 3 000 ep) |

|--------|----------|----------------------------------|

| A — K=16 | 2 GB | ~5 min |

| B-practical — K=32 | 2 GB | ~1 hour |

| B-full/C — K=128 | **24 GB** | ~1 hour (A100) / **42 days** (RTX 3050) |

  

### 6.4 Cleaner recordings

  

Room reflections account for a significant portion of the sinusoidal RMS error (many extracted "tracks" are room modes, not string harmonics). Recording with:

  

- A close microphone in a treated room, or

- A contact pickup (piezo or hex pickup for guitar/piano bridge), or

- A DI signal for electronic instruments

  

would reduce the sinusoidal baseline substantially, giving the matrix less noise to learn and producing more consistent cross-note interpolation.

  

### 6.5 Denser training notes

  

The interpolation bridge graphs (§3.1) show a direct relationship between gap size and interpolation error. Going from 44 notes (~2 semitones) to 88 notes (every semitone — effectively a full clone set) would eliminate the interpolation loss almost entirely for the notes in the set. For a practical "high quality" export without all 88 notes, training every major third (~4 semitones, 22 notes) offers a good quality/cost balance.

  

### 6.6 Adaptive note spacing

  

The current log-uniform spacing ignores the fact that the piano’s timbral variation is not uniform across the keyboard: the bass register (A0–C3) changes more rapidly per semitone than the treble (C5–C8, where notes are simpler and shorter). Allocating more training notes to the bass and fewer to the treble — based on a local "timbral gradient" measured from a cheap sinusoidal synthesis — would improve interpolation quality for a fixed training budget.

  
  

---

  

## 7. Acoustic Examples

  

>  **Renderer note:** Audio playback requires an HTML-capable Markdown renderer (VS Code Preview, GitBook, local HTML export). Place the WAV files in an `audio/` subfolder next to this document.

  

---

  

### 7.1 Reference — original recordings

  

Full 88-note piano played back directly from the raw recordings used for training. Ground truth for all comparisons.

  

<audio  controls>

<source  src="audio/01_original_piano.wav"  type="audio/wav">

<em>(audio/01_original_piano.wav)</em>

</audio>

  

---

  

### 7.2 EMA — 12 notes trained, imagination mode

  

Only 12 log-spaced notes trained (~8 semitone gaps). The bass register is perceptibly different from the treble because the same A0 matrix is stretched across four octaves.

  

<audio  controls>

<source  src="audio/02_ema_12notes_imagination.wav"  type="audio/wav">

<em>(audio/02_ema_12notes_imagination.wav)</em>

</audio>

  

---

  

### 7.3 EMA — 24 notes trained, imagination mode

  

Gaps halved (~4 semitones). Bass register is smoother; transitions between registers are less audible.

  

<audio  controls>

<source  src="audio/03_ema_24notes_imagination.wav"  type="audio/wav">

<em>(audio/03_ema_24notes_imagination.wav)</em>

</audio>

  

---

  

### 7.4 EMA — 44 notes trained, imagination mode

  

Gaps of ~2 semitones. Each key has a training note within one semitone; transitions are nearly imperceptible.

  

<audio  controls>

<source  src="audio/04_ema_44notes_imagination.wav"  type="audio/wav">

<em>(audio/04_ema_44notes_imagination.wav)</em>

</audio>

  

---

  

### 7.5 EMA — 12 notes, blend mode (artefact demonstration)

  

Same 12-note training but rendered in **blend** mode: each source note plays at its own natural pitch and is mixed by weight. Notes between training points sound like a chord of multiple pitches — illustrating why imagination mode is preferred for musical use.

  

<audio  controls>

<source  src="audio/05_ema_12notes_blend.wav"  type="audio/wav">

<em>(audio/05_ema_12notes_blend.wav)</em>

</audio>

  

---

  

### 7.6 Cross-instrument morphing — piano × bell

  

Two `.ema` files loaded simultaneously. `ClashingClonesLever = 0.5` blends both instruments at exact matches; interpolated notes draw from both. The result is a hybrid timbre — piano attack, bell sustain — without retraining on any mixed recording.

  

<audio  controls>

<source  src="audio/06_ema_piano_bell_blend.wav"  type="audio/wav">

<em>(audio/06_ema_piano_bell_blend.wav)</em>

</audio>

  

---

  

## 8. Conclusion

  

The **Track-Coupled Matrix Derivative** provides a principled, compact representation of acoustic instruments. By lifting the fractional derivative from a scalar $\alpha$ to a full $K \times K$ complex matrix $\mathbf{A}$, the operator $(i\omega)^{\mathbf{A}}$ simultaneously captures self-frequency scaling (diagonal) and sympathetic resonance between harmonics (off-diagonal) — phenomena that require physical modelling or large sample libraries in conventional approaches.

  

The model trains in minutes on GPU, exports to a few megabytes (without residual) or roughly the size of the source recordings (with residual), and synthesises in real time on a single CPU core. Beyond faithful cloning, it supports continuous timbral morphing between instruments, per-note ADSR expression shaping, time-varying matrix mutation, and interpolation of pitches never directly recorded.

  

The measured results on a room-recorded grand piano (§3.1, §1.5) confirm the theoretical picture: the matrix correction reduces sinusoidal error by 67 % on average, and the stored residual brings clones to near-perfect quality. Interpolation error decreases predictably with training density and converges toward clone quality as gaps shrink to one semitone.

  

The full source code, training scripts, and example `.ema` files are available as part of the LEPP project. *(GitHub link to be inserted.)* The `.cpp` synthesis engine also implements several related modes (sawtooth-based harmonic series, scalar fractional derivative, matrix spectral) documented separately in the repository readme. This document covers the `EMA` mode exclusively.

  

---

  

*Written for the LEPP documentation, May 2026 — Athens.*