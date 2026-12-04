# Physics and Mathematical Models of Guitar Loudspeakers in Cabinets

Note on sourcing: only a few sources were fetched or searched in this pass (about 6 tool calls). Equations marked [textbook] are standard results (Beranek "Acoustics", Kinsler et al. "Fundamentals of Acoustics", Small 1972-73 JAES). They are reproduced from memory and were not re-checked against a fetched copy, so treat them as UNVERIFIED until checked. Items marked [UNVERIFIED] have no fetched source.

## 1. Lumped-parameter (Thiele-Small) models and how to make them digital filters

### Takeaway
At low frequencies a guitar driver in a box is a 2nd-order mechanical resonator coupled to an RL electrical circuit, and through the box to an acoustic compliance (closed) or a dipole path (open back). Bilinear transform or WDF turn this into a few biquads. Two extras matter for accuracy: a lossy, frequency-dependent voice-coil inductance (Leach, Wright, LR-2), and the amp's output impedance, which turns the impedance peak into a response peak.

### Cited Findings
- Yeh, Bank and Karjalainen (DAFx-08) measured an Engl 1x12 with a Celestion G12 Vintage 30. They found that the biggest audible effects of a guitar cab are linear and that the nonlinear ones are subtle, mostly at low frequencies. Their model was a parallel IIR filter bank (16th and 50th order compared) plus a simple static nonlinearity. They also found the driver too complex to model efficiently in full physical detail. — [DAFx archive](https://dafx.de/paper-archive/details/AG5zvKHmRq14rK8R4Uyvew); [PDF](https://ccrma.stanford.edu/~dtyeh/cabinet08/dafx08cabinet.pdf); [sound examples](https://ccrma.stanford.edu/%7Edtyeh/cabinet08)
- Earlier nonlinear loudspeaker simulation work cited there includes nonlinear WDF (Fränken et al., IEEE 2001), nonlinear state space (Klippel, AES 2001) and Quaegebeur & Chaigne (JAES 2008). — [DAFx-08 PDF](https://ccrma.stanford.edu/~dtyeh/cabinet08/dafx08cabinet.pdf)
- Leach (JAES 50(6):442-450, 2002) models voice-coil inductor losses as a lossless inductor in parallel with a resistor, both frequency dependent. Small-signal this reduces to Z_L(jω) = K·(jω)^n with 0 < n < 1 (the "semi-inductance"). He gives a linear-regression method to extract K and n. — [Leach legacy page](https://leachlegacy.ece.gatech.edu/papers/vcinduc.html); [AES e-lib 11074](https://www.aes.org/e-lib/browse.cfm?elib=11074)
- A 2019 ICA paper places the electrical-part models in order: Thiele (plain Le), Vanderkooy (semi-inductance from eddy currents, Z ∝ sqrt(jω)), Wright (empirical K·ω^X), Leach (K·(jω)^n). — [ICA2019 paper](https://www.pub.dega-akustik.de/ICA2019/data/articles/000557.pdf)
- Klippel's voice-coil impedance note covers the LR-2 model, in which Le is in series with a parallel L2‖R2 branch. — [Klippel Voice Coil Impedance](https://www.klippel.de/fileadmin/klippel/Bilder/Know-How/Literature/Papers/Voice_Coil__Impedance_04.pdf)
- Celestion lists Vintage 30 (8 Ω) Fs = 75 Hz and Re = 7.3 Ω (12.9 Ω for the 16 Ω version). It does not publish Qts or Bl in that sheet. — [Farnell/Celestion datasheet](https://www.farnell.com/datasheets/2623806.pdf); [Celestion product PDF](https://celestion.com/productpdf.php?id=888)

### Equations [textbook, UNVERIFIED]
- Electrical: u = (Re + Z_L(s))·i + Bl·v, where Z_L = s·Le (simple), K·s^n (Leach), or s·Le + (s·L2·R2)/(R2 + s·L2) (LR-2).
- Mechanical: Bl·i = Mms·dv/dt + Rms·v + x/Cms + F_ac, with v = dx/dt and Sd the cone area. Mms includes the air load, about 2·(8/3)ρ0·a³ for a piston in a baffle (two sides).
- Derived values: ωs = 1/sqrt(Mms·Cms); Qms = ωs·Mms/Rms; Qes = ωs·Mms·Re/(Bl)²; Qts = Qms·Qes/(Qms+Qes); Vas = ρ0·c²·Sd²·Cms.
- Closed box: box compliance Cab = Vb/(ρ0·c²), so the system stiffness becomes 1/Cms + Sd²/Cab, giving fc = fs·sqrt(1+α) with α = Vas/Vb and Qtc = Qts·sqrt(1+α). The far-field response is a 2nd-order high-pass: H(s) = s²/(s² + s·ωc/Qtc + ωc²).
- Ported box: a Helmholtz mass Map in series with Cab gives a 4th-order high-pass (Thiele 1971, Small 1973).
- Open back: the front and rear radiate with opposite sign. Far-field on-axis, p ∝ v·(1 − e^{−jωd/c}) with d the effective front-to-back path. This gives a +6 dB/oct dipole rolloff below f ≈ c/(2d) and comb ripples above it. The back-wall cavity adds a weak resonance [UNVERIFIED as a closed formula; d is fitted].
- Amp coupling: drive with a source impedance Zs (a valve amp with low feedback has Zs of a few Ω up to Re). Replace Re with Re + Zs. Higher Zs raises Qes and lifts the bass peak and the rise in the treble from Le.
- Discretization: put the analog transfer function V/U (or p/U) through the bilinear transform with the resonance pre-warped. Alternatively, build a WDF: series and parallel adaptors for Re, Le, a gyrator (Bl) and Mms/Cms/Rms. The WDF route keeps nonlinear Bl(x) and Cms(x) inside the network. Fractional s^n can be approximated with a ladder of RL sections (a few poles and zeros over 100 Hz-10 kHz) [UNVERIFIED specific design; standard Oustaloup-type method].

### Inferences
- For a real-time sim, a 2-3 biquad lumped core plus a lossy-Le network gives the correct bass, resonance and Zs interaction. All of the 1-6 kHz character must come from the breakup (section 2) and mic/radiation (section 3) stages.

### Gaps
- No verified full T/S set (Qts, Bl, Mms, Le) for the V30 or Greenback was found. Measure it yourself (impedance sweep) or use third-party measurements.

## 2. Cone breakup and modal models

### Takeaway
Above roughly 1 kHz a paper guitar cone stops acting as a piston. Bending (radial and circumferential) modes of the conical shell, plus surround and dust-cap resonances, produce the peaks and notches that give each speaker its character in the 1-6 kHz range. A modal sum of 20-60 damped resonators, each with a radiation weight, is cheap enough for real time.

### Cited Findings
- Frankort, "Vibration Patterns and Radiation Behavior of Loudspeaker Cones", JAES 26(9):609-622, 1978. Computer modelling of cone vibration explains the response irregularities long seen in acoustic measurements, and can guide the choice of dimensions and material. Based on his 1975 Delft thesis (Philips Res. Rep. Suppl. 1975 no. 2). — [AES e-lib 3251](https://www.aes.org/e-lib/browse.cfm?elib=3251); [CRL catalogue](https://catalog.crl.edu/Record/f64b26ef-e5c8-588c-b2e8-0ec7b7930dab/Description?lng=eu)
- A cone acts as a rigid body only at low frequency. Bending modes and higher-order resonances then shape the output. Laser speckle imaging shows these modes. — [IOA, Brooke](https://www.ioa.org.uk/system/files/publications/M%20BROOKE%20THE%20VIEWING%20OF%20LOUDSPEAKER%20MODES%20BY%20LASER%20SPECKLE.pdf)
- FEM of a cone loudspeaker (Ueno et al., 1978) matched the measured vibration patterns. A spider resonance reduced the smoothness of the SPL response. — [J-STAGE JASJ 34(8)](https://www.jstage.jst.go.jp/article/jasj/34/8/34_KJ00001454601/_article/-char/en)

### Equations / model [UNVERIFIED, standard modal theory]
- Cone displacement w(r,θ,t) = Σ_m q_m(t)·φ_m(r,θ). Each modal coordinate obeys q̈_m + (ω_m/Q_m)·q̇_m + ω_m²·q_m = Γ_m·F_coil(t)/M_m, where Γ_m = φ_m at the voice-coil ring.
- Only axisymmetric modes (n = 0 circumferential order) are driven by an ideal centred coil. Non-axisymmetric modes (n ≥ 1) appear through asymmetry and rocking, and can be offered as a "wear/imperfection" knob.
- On-axis far-field pressure is p(ω) ∝ jωρ0 Σ_m Q̇_m(ω)·∫ φ_m(r)·e^{jkΔ(r)} dS. The cone depth adds a phase delay Δ(r), and the integral is the modal "radiation weight" w_m(ω). Modes with nodal circles radiate partly out of phase and cancel, which causes notches. In DSP: y = Σ_m g_m·BPF_m(x), a parallel resonator bank, which matches the parallel filter structure of Yeh/Bank above.
- Paper cones have η ≈ 0.02-0.05 loss factor, so Q_m ≈ 20-50 [UNVERIFIED value].
- Surround resonance: when the surround's outer half-wave moves in anti-phase with the cone, it produces a dip, typically several hundred Hz to 1.5 kHz [UNVERIFIED].

### Inferences
- A practical method: fit ω_m, Q_m and g_m from one published frequency-response plot per speaker model (Celestion datasheets print SPL curves). This stays "purely mathematical" with no IR capture. Mic distance and angle then change the w_m weights through section 3.

### Gaps
- Kaizer (1987, Volterra loudspeaker modelling), Suzuki & Tichy and Klippel's distributed-parameter (scanning vibrometer) application notes were not fetched in this pass.

## 3. Radiation, near-field mic, baffle, multiple cones

### Takeaway
A close mic (1-30 cm) sits in the near field of a 12" cone (a ≈ 0.12-0.13 m). On-axis pressure there oscillates with frequency, and position across the cone strongly changes the treble. Model it with a ring decomposition of the (modal) cone velocity.

### Equations [textbook, Kinsler ch. 7 / Beranek; UNVERIFIED]
- Rayleigh integral: p(r) = (jωρ0/2π) ∫_S v_n(r_s)·e^{−jkR}/R dS.
- Rigid piston, on-axis near field: |p(z)| = 2ρ0·c·U0·|sin( (k/2)·(sqrt(z²+a²) − z) )|. There are nulls at z where sqrt(z²+a²) − z = nλ. The Rayleigh distance a²/λ marks the transition to far field (about 2 m at 4 kHz for a 12").
- Far-field directivity: D(θ) = 2·J1(ka·sinθ)/(ka·sinθ). For a 12" cone ka = 1 at about 430 Hz, so the speaker beams strongly above 2 kHz. This is why off-axis mic placement darkens the tone.
- Off-axis or close mic numerical method: split the cone into N concentric rings (and sectors for an off-axis position). Use the ring velocity from the modal sum, each ring's distance R_i to the mic, and sum (v_i·dS_i/R_i)·e^{−jkR_i}. Precompute this offline into a FIR or a modal weight table per mic position. A cheaper option is a few delay taps plus the modal bank.
- Radiation impedance of a baffled piston: Z_r = ρ0·c·πa²·[1 − J1(2ka)/(ka) + j·H1(2ka)/(ka)].
- Box and baffle diffraction: the radiation changes from 4π to 2π, giving a +6 dB step centred near f ≈ c/(π·W) (W = baffle width) with ripple from edge sources. A model of 2-4 delayed edge sources is enough (Vanderkooy edge diffraction) [UNVERIFIED].
- 4x12: four sources at positions r_j. A close mic is dominated by one cone, plus the others delayed by |r_j − r_mic|/c with 1/R gain, which gives comb filtering. In the far field the array beams (sinc pattern) along the line of drivers.
- Open back: add the rear radiation with sign −1, a delay of d/c, and a low-pass for the cabinet wrap-around (section 1).

### Gaps
- No fetched source for the diffraction parameters of guitar cabinets in particular.

## 4. Nonlinear behaviour

### Takeaway
The Klippel lumped model makes Bl(x), Kms(x) and Le(x,i) polynomials in excursion x, coupled with a thermal model for Re(T). For guitar use, the audible parts are power compression (Re rising with heat, a few dB at full power), excursion distortion near fs and below, and some Le(x) intermodulation. All of them are subtle next to the linear response (Yeh et al.).

### Cited Findings
- Klippel's LSI3 describes the large-signal model as the small-signal model with displacement-varying inductance, force factor and compliance, and it identifies thermal parameters too. — [Klippel LSI3](https://klippel.de/manuals/transducer-parameter-identification/lsi3/lsi3.html)
- Klippel's AES paper on heat transfer models the interaction of electromechanical and thermal mechanisms, verified on drivers. Traditional models use integrator equivalent circuits with amplitude-independent parameters. — [AES e-lib 12980](https://aes2.org/publications/elibrary-page/?id=12980)
- Re, Bl(x), Cms(x) and Le(x) depend on both displacement and coil temperature. Klippel fits polynomials of order 4-8. Polynomials can turn negative outside the measured range (for example Bl < 0), so a bounded form (such as a Gaussian) is safer. — [US patent 10381994](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/10381994)
- Yeh et al. found that the nonlinear effects of a V30 cab are subtle and mainly low frequency. — [DAFx-08](https://ccrma.stanford.edu/~dtyeh/cabinet08/dafx08cabinet.pdf)

### Equations [UNVERIFIED forms, standard in the Klippel literature]
- Bl(x)·i = Mms·ẍ + Rms·ẋ + Kms(x)·x + ..., and u = Re(T)·i + d(Le(x)·i)/dt + Bl(x)·ẋ. The reluctance force ½·i²·dLe/dx also appears.
- Bounded forms: Bl(x) = Bl0·exp(−(x/xb)²), and Kms(x) = K0·(1 + k2·x² + k4·x⁴) (stiffening).
- Thermal (two time constants): P = i²·Re. The coil (Rtv, Ctv, τv ≈ seconds) is in series with the magnet/frame (Rtm, Ctm, τm ≈ minutes): ΔTv = P·Rtv·(1−e^{−t/τv}) + P·Rtm·(1−e^{−t/τm}). Then Re(T) = Re0·(1 + 0.00393·ΔT) for copper. Run it at control rate.
- Doppler distortion: a time-varying delay τ(t) = x(t)/c applied to the radiated signal (a fractional delay line driven by the LF excursion).

## 5. Optional noise and defect sources (default 0)

### Takeaway
These can be optional knobs with weak physical grounding: rub and buzz (an impulsive or noise burst gated when |x| or ẋ crosses a threshold, high-passed above 2 kHz), Doppler IM (above), a loose dust cap (a soft clipping on a dust-cap mode resonator), and voice-coil rub (noise ∝ |ẋ| when x exceeds an offset). Klippel's rub and buzz detection literature frames these as impulsive high-order distortion [UNVERIFIED, not fetched].

### Gaps
- No fetched primary source for parametric rub and buzz synthesis models. These knobs are design choices, not validated physics.
