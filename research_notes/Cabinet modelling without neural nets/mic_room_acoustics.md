# Acoustics of close-miking a guitar cabinet, and of the room (math-only real-time cab sim)

Note on sourcing: few primary papers could be read in full (AES papers are paywalled). Equations marked **[textbook, unverified here]** are standard results (Kinsler & Frey, Beranek, Morse & Ingard) written from knowledge, NOT checked against a fetched source in this session. Check them before relying on exact constants.

## 1. Near-field radiation of a cone: what a close mic picks up

### Takeaway
A close mic (1-30 cm) sits in the piston's Fresnel near field, where on-axis pressure has deep position- and frequency-dependent peaks/nulls, and the mic hears different parts of the cone with different delays. Practitioners consistently report centre = bright/fizzy, edge = dark/more bass; this carries over into IRs.

### Cited Findings
- Keele (JAES vol. 22 no. 3, April 1974): for ka < 1, near-field pressure at the cone centre is proportional to far-field pressure with a frequency-independent factor depending on piston radius / measurement distance; one centre-of-cone near-field measurement gives total radiated power, response and distortion — [AES e-lib 2774](https://aes2.org/publications/elibrary-page/?id=2774); mirror [manuals.plus](https://manuals.plus/m/e0fceae13a1ba8d9f8d0a81b3a2591913cf8a3a0e86406a7b771fe37b98c1124) (third-party copy, verify).
- Kessel (AES Conv. 85, 1988) notes Keele's transformation neglects cabinet diffraction and derives one that includes it — [AES e-lib 10235](https://www.aes.org/e-lib/browse.cfm?elib=10235).
- Stepanishen's impulse-response method: the time-domain spatial impulse response of a baffled piston; its Fourier transform gives the steady-state pressure. Near the piston edge impulse-response computations suffer aliasing/singularities; "fast near-field method" (McGough et al.) is reported to be more accurate and faster — [PMC2292796](https://pmc.ncbi.nlm.nih.gov/articles/PMC2292796), [PMC2517239](https://pmc.ncbi.nlm.nih.gov/articles/PMC2517239).
- Stepanishen JASA 70, 1176-1181 (1981) used Bessel-function expansions for non-uniform (non-rigid) piston velocity — cited in [Janssen p194](https://nuhagphp.univie.ac.at/janssen/data/p194.pdf); Aarts & Janssen give analytic on-axis pressure per radially symmetric Zernike velocity term (useful for a cone that is not a rigid piston: cap vs cone vs surround) — same source.
- The on-axis field of a plane piston has well-known axial maxima/minima used as an FEM benchmark — [Esward & Bangash, IOA](https://www.ioa.org.uk/system/files/proceedings/tj_esward_ma_bangash_prediction_of_near-field_behaviour_of_transducers_a_comparison_of_the_finite_elem.pdf).
- Practitioners: centre is brightest; "almost all of the fizz present in the centre position" is rolled off at the edge; large drivers radiate HF mainly from the centre — [Sound on Sound](https://www.soundonsound.com/sos/aug07/articles/guitaramprecordingaudio.htm); centre brighter, edge darker + more low end — [Sweetwater](https://www.sweetwater.com/insync/top-10-tips-miking-amp-cabinets/); closer = more bass, toward centre = more mids, toward surround less mid/upper-mid — [zZounds](https://blog.zzounds.com/2018/03/30/guitar-amp-microphone-placement/).
- Premier Guitar compared real mics and IRs: the same tonal characteristics from mic placement hold in the IRs — [Premier Guitar](https://www.premierguitar.com/diy/amp-micing-vs-impulse-responses).
- "Case AES 2010" guitar mic placement paper: NOT FOUND in search (gap).

### Equations [textbook, unverified here]
- Rayleigh integral (baffled planar source, normal velocity u_n): p(r,ω) = (jωρ0/2π) ∫_S u_n(r_s) e^{-jkR}/R dS, R = |r - r_s|, k = ω/c.
- Rigid piston radius a, on-axis at distance z: p(z) = 2ρ0 c U0 · sin[(k/2)(√(z²+a²) - z)] (magnitude), i.e. p(z,t) ∝ u(t - z/c) - u(t - √(z²+a²)/c). On-axis spatial impulse response is just TWO delta-like terms (direct from centre, edge wave from rim) — this is a cheap real-time model: a "centre" tap and an inverted "edge" tap with delay difference Δ = (√(z²+a²) - z)/c. Nulls where kΔc = 2πn.
  - Example: a = 0.13 m (12" cone effective), z = 0.025 m → Δ path ≈ 0.107 m → first null ≈ c/0.107 ≈ 3.2 kHz (computed here, rigid-piston assumption; real cones break up so nulls are smeared).
- Off-axis spatial impulse response (Stepanishen 1971): h(r,t) = c·Ω(t)/(2π), where Ω(t) is the arc angle of the circle of radius c·t (centred on the mic's projection) lying inside the piston. Implement as a short FIR per mic position (piecewise arccos formula), computed off-line on parameter change.
- Far field (kr ≫, r ≫ a²/λ): directivity D(θ) = 2 J1(ka sinθ)/(ka sinθ). Rayleigh distance ≈ πa²/λ marks near/far transition (≈ 0.53 m at 10 kHz for a=0.13 m, computed).
- Real cone ≠ piston: model velocity distribution u(r_s,ω) as rings (dust cap, cone annuli, surround) each with its own frequency response (breakup) and delay; sum ring impulse responses (each ring = difference of two discs). This is the Zernike/Bessel extension above.

### Inferences
- A practical, NN-free close-mic model = (driver ring velocities as filters) × (ring spatial impulse responses to mic point) summed, recomputed into one FIR when the mic moves; per-sample cost = one convolution.
- Mic-to-edge offset changes Δ asymmetrically, so moving the mic laterally moves comb nulls — matches "position sweeps" heard in real IR packs.

### Gaps
- No measured spectra vs position (cap / cap edge / cone / edge) at 1-30 cm found in an accessible primary paper. Loudspeaker near-field scanning (Klippel NFS) literature not fetched.

## 2. Microphone models

### Takeaway
First-order patterns = A + B cosθ; the gradient part B gets a near-field bass boost ~ (1 + 1/(jkr)); omnis have none; cardioid gets about half the boost of a figure-8. Commercial products model mics mostly by captured IRs, with "proximity" as a low-end control.

### Cited Findings
- Proximity effect becomes noticeable around 1 m for a pressure-gradient mic and grows closer; cardioid shows half the effect of figure-8 — [Sound on Sound: Proximity Effect](https://www.soundonsound.com/techniques/proximity-effect).
- Proximity bass tip-up depends only on source distance and frequency, not loudness — [SOS Q&A](https://www.soundonsound.com/sound-advice/q-does-strength-proximity-effect-depend-volume-source).
- Patterns written as weighted omni + figure-8: omni [1,0], cardioid [0.5,0.5] — [zenodo 1282755](https://zenodo.org/records/1282755/files/article.pdf).
- Fractal Cab block: "Proximity" adjusts virtual mic distance (near/far-field), higher = closer; older units' MIC option only enabled Proximity = low-end change; mic modelling only for IRs without mic colouring, only stock mics — [Fractal wiki Cab](https://wiki.fractalaudio.com/gen1/index.php?title=Cab) and forum (community, not authoritative).
- DynaCab/Cab-Lab 4: multi-mic "3D" grids of IR captures, user selects mic + position + distance (i.e. interpolated captured IRs, not physics) — [Fractal shop](https://shop.fractalaudio.com/products/dynacab-pack-1x12-west-coast-classic), [KVR](https://www.kvraudio.com/product/cab-lab-4-by-fractal-audio-systems).

### Equations [textbook, unverified here]
- Point source, distance r: pressure p ∝ e^{-jkr}/r; radial particle velocity u = p/(ρc)·(1 + 1/(jkr)).
- First-order mic output: E(θ,ω) = A + B cosθ (1 + 1/(jkr)), A+B=1. Omni A=1; cardioid A=B=0.5; supercardioid ≈ 0.37/0.63; hypercardioid 0.25/0.75; figure-8 B=1.
- Proximity gain of gradient term: |1 + 1/(jkr)| = √(1 + 1/(kr)²); corner f_c = c/(2πr) (r=2.5 cm → ≈2.2 kHz; r=30 cm → ≈180 Hz, computed). Gradient mics are mass-controlled to be flat in far field, so near field gives +6 dB/oct rising below f_c. Implement as 1st-order shelf: H = A + B·(s + ω_c)/s with ω_c = c/r, plus a HPF to stop infinite DC gain (real mic LF rolloff).
- Caveat: a cone is not a point source; at 1-5 cm the "r" for proximity is effectively larger/ill-defined (large source ⇒ less proximity boost than point formula predicts). [inference]
- Diaphragm size: HF on-axis rise/off-axis loss when diaphragm diameter ~ λ (≈ c/d: 25 mm → ~14 kHz). Polar becomes narrower at HF. [textbook]

### Gaps
- No measured polar datasets for SM57/MD421/R121/U87 fetched (manufacturer sheets exist as PDFs; not retrieved).

## 3. Multiple mics: time of flight, phase, summing

### Takeaway
Two mics at distances d1,d2 sum with delay τ = (d2-d1)/c, producing comb nulls at f = (2n+1)/(2τ); commercial sims auto-align by default and offer an explicit "phase/distance" control to reintroduce combing.

### Cited Findings
- Two Notes: proprietary alignment algorithm removes phase issues between two virtual mics regardless of placement (manufacturer forum statement, unverified) — [rig-talk](https://www.rig-talk.com/forum/threads/torpedo-studio-mic-distance-delay.180165).
- Variphi "emulates two microphones… controlling the distance, and hence phase relation" — [VM-202 manual](https://www.manualsdir.com/manuals/742887/two-notes-vm-202.html?page=30); VM-202 distance from front and from speaker axis — same.
- SOS on two-mic guitar tracking — [SOS](https://www.soundonsound.com/techniques/two-mic-guitar-tracking) (not fetched in detail).

### Equations [standard]
- y = g1 x(t-d1/c) + g2 x(t-d2/c) ⇒ |H| = |g1 + g2 e^{-jωτ}|; equal gains: first null at 1/(2τ). 1 cm offset → τ=29 µs → first null 17 kHz; 10 cm → 1.7 kHz.
- Polarity flip: nulls move to f = n/τ (incl. DC: thin bass).
- Alignment: integer delay + fractional (Lagrange/Thiran allpass) delay; estimate by cross-correlation peak or IR onset. Note close mic's own Δ (section 1) means "alignment" is ambiguous above a few kHz.

### Gaps
- No academic paper on optimal time-alignment for guitar cab dual mics found.

## 4. Room modelling

### Takeaway
Cheap standard: image-source method for a handful of early reflections (floor bounce most important for a cab on the floor), plus an FDN (Jot) late tail; this hybrid is established in the literature.

### Cited Findings
- Allen & Berkley 1979, "Image method for efficiently simulating small-room acoustics", JASA 65(4), rectangular room, time-domain image expansion — [PDF](https://jontalle.web.engr.illinois.edu/Public/Allen-pdf/AllenBerkley79.pdf). Equivalent to ray tracing for rectangular rooms; full-IR convolution historically expensive — [arxiv 1502.05751](https://arxiv.org/pdf/1502.05751v1).
- FDN: multichannel extension of Schroeder; parallel delay lines, unitary feedback matrix; Jot & Chaigne added absorptive filters in the loops for frequency-dependent RT; low cost, good quality — [Laursen thesis](https://projekter.aau.dk/projekter/files/311533461/Thesis___Anders_Laursen.pdf).
- Hybrid: image-source early reflections + FDN tail (RAZR) — [Wendt et al. 2014 JAES](https://medi.uni-oldenburg.de/razr/files/Wendt_et_al_2014_JAES.pdf); Kendall & Martens 1984 recirculating network matched to image model (same source).
- Close + room mic combination is common practice — [Premier Guitar](https://www.premierguitar.com/gear/going-the-distance-using-both-close-and-room-mics).

### Equations [textbook, unverified here]
- Image source: for source s, mirror across each wall; image order n path length R_i, contribution β^{n} · e^{-jkR_i}/R_i (β = wall reflection coefficient √(1-α)); delay R_i/c. Fractional delays needed.
- Floor bounce under a cab: mic at height h_m, cone centre at h_s, horizontal distance d: R_direct = √(d²+(h_s-h_m)²), R_floor = √(d²+(h_s+h_m)²). Close mic (d ≈ 2 cm): floor path ≫ direct, level ratio ≈ R_d/R_f ⇒ −20…−30 dB → negligible; important for room/ambient mic (d ~1-3 m) where it gives a comb with first null c/(2(R_f-R_d)). [computed inference]
- Sabine RT60 = 0.161 V / (Σ S α). FDN delay-loop gain for RT60: g_i = 10^{-3 m_i /(fs·RT60)} for delay m_i samples.
- Typical cheap FDN: N=4…16 delays, Hadamard/Householder matrix, 1st-order shelving absorption per line.
- Cab itself is a directional source; room mic needs cab directivity (back-open vs closed) — closed back ≈ front only; open back adds a delayed inverted rear source (dipole-ish). [inference]

### Gaps
- No measured data found on iso booth IRs or "amp in room" ambient mic spectra.

## 5. Why simulated cabs sound boxy / fizzy / fake / real

### Takeaway
Evidence here is anecdotal: fizz = excess HF from cone-centre/breakup region at close distance; darkness/body come from edge placement and proximity; "fake" often blamed on static IRs lacking interaction and room. No rigorous perceptual study found.

### Cited Findings
- Centre placement = most fizz; edge rolls it off — [SOS](https://www.soundonsound.com/sos/aug07/articles/guitaramprecordingaudio.htm).
- Longer sine sweeps give more reliable IR captures than short pulses — [ToneX capture guide](https://funkybotseviltwin.github.io/ToneXCaptures/ir-capturing.html).
- Angling mic 45° gives tighter, warmer sound — [Sweetwater](https://www.sweetwater.com/insync/top-10-tips-miking-amp-cabinets/).

### Inferences
- Fizz control: model cone breakup (2-6 kHz resonances) on the cap/centre ring; edge ring mostly LF, so lateral mic movement crossfades these.
- "Boxy": likely cabinet internal standing waves / low-mid resonance (100-400 Hz) and lack of near-field comb movement; untested here.
- Small time-varying modulation (speaker excursion, air movement) and nonlinear speaker behaviour are often cited informally as missing from static IRs — unverified.

### Gaps
- No peer-reviewed listening test on cab-sim realism found; York Audio / OwnHammer / Celestion documentation not retrieved.
