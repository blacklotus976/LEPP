# Cabinet modelling without neural nets: filter fitting, IR convolution, position interpolation

Note: this was a short research pass. Items marked [UNVERIFIED] come from background knowledge and were not confirmed against a source in this session. Check them before relying on them.

## Fixed-pole parallel filters, warped IIR, Kautz filters, and classic fits: how many sections does a cab need?

### Takeaway
Bank's fixed-pole parallel second-order filters are the best accuracy-per-CPU fit for a smooth, log-resolution magnitude target. You fix the poles on a log grid (for example 3 per octave gives about 1/6-octave resolution), then solve the weights by linear least squares in closed form. Each section costs 4 multiplies. That makes them cheaper than Kautz filters and mathematically equivalent to them. No published section count for a guitar cab was found. An estimate is 40 to 100 real poles (20 to 50 sections).

### Cited Findings
- Method: pole frequencies are fixed in advance (often on a log grid), and only the output weights are estimated, by least squares, in closed form. An optional FIR part handles non-minimum-phase content. Pole placement sets the frequency resolution, so a fixed pole set acts as automatic smoothing. — [Bank parfilt page](http://home.mit.bme.hu/~bank/parfilt/)
- Resolution: 1/6-octave resolution means 3 poles per octave. A third-octave example uses 16 pole pairs from 20 Hz to 20 kHz. — [Bank parfilt](http://home.mit.bme.hu/~bank/parfilt/)
- A 40th-order parallel filter equalizes a loudspeaker-room response. An N=1000 FIR still failed at low frequencies. — [Bank parfilt](http://home.mit.bme.hu/~bank/parfilt/)
- Cost: 4 multiplies and 4 adds per second-order section, versus 6 and 8 for a Kautz section. Parallel filters are "mathematically equivalent" to Kautz filters and equally flexible. With log-spaced poles they beat a traditional IIR filter of the same order. — [Bank parfilt](http://home.mit.bme.hu/~bank/parfilt/)
- Warped IIR: a single warping factor of 0.9 does not cover the band edges. Dual-band warping (0.986 and 0.65, poles combined) covers 20 Hz to 20 kHz. Poles taken from a warped design give practically the same response as the warped filter. — [Bank parfilt](http://home.mit.bme.hu/~bank/parfilt/)
- Numerics: partial-fraction conversion becomes unreliable above about N=200. A robust conversion is shown for N~1000. See "Converting IIR filters to parallel form" (SPM 2018) and the delayed parallel filter with an FIR part (AES 136, 2014). — [Bank parfilt](http://home.mit.bme.hu/~bank/parfilt/)
- Key papers: SPL 2008 (perceptually motivated EQ); SPL 2011 (log-scale design with complex and magnitude-only specs); SPL 2011 with Ramos (pole positioning from smoothing plus multiband warping); AES 2013 (comparison of pole positioning strategies); JAES 2022 review "Warped, Kautz, and Fixed-Pole Parallel Filters: A Review". MATLAB code is on the same page. — [Bank parfilt](http://home.mit.bme.hu/~bank/parfilt/)
- The parfilt page has no guitar cabinet example. Its guitar work concerns bridge admittance. The closest analogue is loudspeaker-room EQ. — [Bank parfilt](http://home.mit.bme.hu/~bank/parfilt/)
- [UNVERIFIED] Background on the other methods:
  - Härmä et al. 2000 (JAES 48(11)) is the standard warped-filter reference.
  - Kautz filters: Paatero & Karjalainen (JAES 2003), "Kautz filters and generalized frequency resolution".
  - Prony and Steiglitz-McBride fit the time-domain IR with general poles. They become ill-conditioned at high order unless warped.
  - Yule-Walker gives a magnitude-only fit.

### Inferences
- Recommended pipeline for a cab:
  1. Make the measured IR minimum-phase (cepstral method).
  2. Keep the bulk delay as a separate parameter.
  3. Place about 3 to 4 poles per octave from 40 Hz to 12 kHz (about 25 to 35 pole pairs), denser where the cab has its resonance and its cone break-up peaks.
  4. Least-squares fit the weights.
  
  That costs roughly 120 to 160 multiplies per sample. A 1024-tap direct FIR costs about 1024.
- Because the poles stay fixed across all mic positions, only the linear weights depend on position. The weights can be interpolated linearly with no stability risk. This is the main reason to choose the fixed-pole method for a parametric cab.
- A cab response is mostly minimum-phase except for the propagation delay, so the excess-phase part can be a pure delay. A small FIR part can hold any residue.

### Gaps
- No published section count for a "perceptually transparent" guitar cabinet was found. It needs testing in-house.
- The full text of the JAES 2022 review was not read. Its quantitative comparison tables are not captured here.

## Partitioned convolution and how long a cab IR needs to be

### Takeaway
Most practitioners use 20 to 43 ms (1024 to 2048 samples at 48 kHz). At that length, direct-form or uniformly partitioned FFT convolution is cheap. Non-uniform partitioning (Gardner 1995, Wefers) only pays off for long IRs such as room tails.

### Cited Findings
- Recommended capture length is 20 to 41 ms. Longer captures pick up room effects and add latency. — [Sound On Sound, Colin Cartmell on cab IRs](https://www.soundonsound.com/techniques/colin-cartmell-making-great-guitar-cab-irs)
- Dissent: some IRs carry significant energy past 20 ms, attributed partly to room low-frequency modes. — [Fractal forum](https://forum.fractalaudio.com/goto/post?id=925757)
- 1024 or 2048 samples is typical for cabs. Longer IRs keep more low-frequency detail. — [Tone3000 guide](https://www.tone3000.com/guides/what-is-an-impulse-response-ir-beginner-guide-guitarists)
- 2048 samples at 48 kHz is about 43 ms. — [Bonedo](https://www.bonedo.de/artikel/impulse-responses-und-gitarrenboxen/)
- For long filters, non-uniform partitioning is more favourable, but it is harder to implement and restricts filter exchange. Uniformly partitioned convolution has an optimal partition size for a given setup. — [Wefers & Vorländer, DAFx 2011](https://www.dafx.de/paper-archive/2011/Papers/74_e.pdf)
- Small sub-filters are needed for low latency, while long parts are more efficient. Finding the optimal partition is non-trivial. — [Time-variant OLA in partitions](https://ar5iv.labs.arxiv.org/html/2310.00319)
- [UNVERIFIED] Further references:
  - Gardner 1995 (JAES 43(3)), "Efficient convolution without input-output delay", proposed zero-latency convolution with a direct-form head plus FFT blocks of doubling size.
  - Wefers' 2015 RWTH thesis, "Partitioned convolution algorithms for real-time auralization", is the comprehensive cost analysis.
  - A uniformly partitioned FDL with block size B costs about O(log B + N/B) per sample.

### Inferences
- A 1024-tap cab at block size 64 with uniformly partitioned overlap-save (16 partitions) costs on the order of 100 to 200 multiplies per sample. A zero-latency version needs a direct-form head of 64 taps. A fitted parallel filter costs about the same and gives continuous parameter control. Convolution is exact but harder to morph.
- Changing the IR every block while moving the mic requires crossfading two convolver outputs, which doubles the cost. Updating parallel-filter weights is free by comparison.

### Gaps
- Wefers' thesis numbers were not fetched.

## Interpolating between measured IRs (DynIR, Dyna-Cab, HRTF literature)

### Takeaway
Neither Two Notes nor Fractal publishes how its interpolation works. The HRTF literature is consistent on one point: remove or align the time of arrival first, then interpolate the (minimum-phase or magnitude) remainder, then add an interpolated delay back. A naive crossfade between IRs with different arrival times produces comb filtering.

### Cited Findings
- DynIR: Two Notes markets 8 mics per cab and about 20,000 mic-position variants. The method is not documented. Forum posters guess it uses dense captured grids. — [Two Notes blog](https://us-store.two-notes.com/blogs/news/what-is-the-difference-between-dynir-and-impulse-response); [Fractal forum](https://forum.fractalaudio.com/goto/post?id=2404045)
- Time alignment generally improves any HRTF interpolation method, though by varying amounts. A post-interpolation magnitude correction further reduces error (tested on 96 HUTUBS sets). — [Arend et al. 2023, arXiv 2303.09966](https://arxiv.org/pdf/2303.09966.pdf)
- Minimum-phase plus delay is the standard approach. Alternatives to phase interpolation exist. — [Maynooth binaural paper](https://mural.maynoothuniversity.ie/id/eprint/2334/1/VL_Binaural_paper_15.pdf)
- Time-alignment preprocessing methods have been compared. — [Azaripasand & Seeber, DAGA 2024](https://mediatum.ub.tum.de/doc/1742359/yarc7fw8hqlq98ks0sb8lmmyv.Azaripasand,%20Seeber%20-%20DAGA2024%20-%20HRTF)
- RIR interpolation must temporally align the main features before interpolating, for example with dynamic time warping. — summarised from [search hit](https://www.ioa.org.uk/system/files/publications/D%20Carugo%20%20A%20method%20for%20moving%20virtual%20microphones%20using%20acoustic%20measurement%20data%20from%20musical%20instruments%20.pdf) (title: "a method for moving virtual microphones using acoustic measurement data from musical instruments", a close analogue; not read in full)
- [UNVERIFIED] Fractal Dyna-Cab is believed to use a grid of captured positions with blending. No primary documentation was found.

### Inferences
- Recommended approach:
  1. For each measured position, estimate the onset delay and convert the rest to minimum phase.
  2. Interpolate the log-magnitude on an ERB or 1/N-octave grid, or interpolate the parallel-filter weights over a fixed pole set.
  3. Interpolate the delay separately, using a fractional delay line.
  
  Avoid interpolating raw direct-form IIR coefficients, which is unstable. Interpolating poles is possible but needs pole matching. A shared fixed pole set avoids that problem.

### Gaps
- No primary DynIR or Dyna-Cab algorithm description is available.

## Hybrid approaches and psychoacoustic error metrics

### Takeaway
Use a fitted low-order core (measured or physically simulated) plus parametric layers:
- proximity effect as a low shelf that depends on distance
- a 1/r delay and gain for distance
- an off-axis low-pass that depends on angle
- room early reflections

Judge fits by log-spectral error after 1/3- to 1/6-octave or ERB smoothing. The literature has no hard cab-specific inaudibility threshold.

### Cited Findings
- The fixed-pole design is described as "an efficient alternative to complex smoothing". The fit itself implements smoothing, so the error is effectively a smoothed log-spectral error. — [Bank parfilt (AES 128, 2010)](http://home.mit.bme.hu/~bank/parfilt/)
- [UNVERIFIED] HRTF and loudspeaker EQ studies commonly treat a log-spectral distance of about 1 dB in ERB bands as near the just-noticeable difference. Spectral peak level JNDs are roughly 0.5 to 1 dB for broad features. This needs sourcing.

### Inferences
- Suggested acceptance criterion: under 1 dB RMS error on a 1/6-octave smoothed magnitude from 80 Hz to 8 kHz, and peak error under 3 dB. Validate with ABX listening tests.

### Gaps
- No source was found that gives a cab-specific audibility threshold or a hybrid physical-plus-fit cab paper.
