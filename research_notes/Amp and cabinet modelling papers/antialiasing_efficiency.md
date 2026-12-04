# Anti-aliasing and CPU efficiency for real-time nonlinear VA guitar amp models

Research was limited to about 10 web searches; full PDFs were not opened, so details come from abstracts, repository records and search excerpts. Our design for comparison: 2-8x oversampling (minimum-phase half-band IIR), ADAA1 static waveshapers, tabulated triode curves, double-precision hysteresis.

## ADAA: orders, stateful systems, WDF, limits

### Takeaway
ADAA1 for static shapers is the established baseline. Higher orders reduce aliasing further. Stateful systems need special treatment: Holters fuses the ADAA nonlinearity with the integrator to remove the half-sample delay inside feedback loops, and WDF models with one nonlinearity have an arbitrary-order method (Albertini et al.). ADAA adds a low-pass (sinc-like) droop and a delay, which change frequency response when stages are cascaded with filters in between.

### Annotated bibliography
- **Parker, Zavalishin, Le Bivic (2016), "Reducing the aliasing of nonlinear waveshaping using continuous-time convolution", DAFx-16.** This paper introduced ADAA (first order). Background and derivation are in [Chowdhury ADAA notebook](https://ccrma.stanford.edu/~jatin/Notebooks/adaa.html). I did not fetch the paper itself, and the title is given from memory.
- **Bilbao, Esqueda, Parker, Välimäki (2017), "Antiderivative Antialiasing for Memoryless Nonlinearities", IEEE SPL 24(7):1049-1053, DOI 10.1109/LSP.2017.2675541.** It generalises ADAA to higher-order antiderivatives. The first order is equivalent to Parker et al. Higher orders give "considerable improvement" in SNR over first order at reduced oversampling. — [dblp](https://dblp.org/rec/journals/spl/BilbaoEPV17), [Edinburgh PDF](https://core.ac.uk/download/322479137.pdf)
- **Esqueda, Bilbao, Välimäki (2016), "Aliasing Reduction in Clipped Signals", IEEE TSP.** It covers BLAMP correction for hard clipping and introduces polyBLAMP (B-spline polynomial). The 2-point and 4-point versions improve SNR by about 12 dB and 20 dB on average. They are cheaper than oversampling, add less latency and do not overshoot the clip level. — [PDF](https://www.pure.ed.ac.uk/ws/files/26997332/07499828.pdf)
- **Esqueda, Välimäki, Bilbao (2016), "Rounding Corners with BLAMP", DAFx-16.** It extends BLAMP to discontinuities in the first derivative. It reports aliasing reduced by up to 50 dB and SNR improved by about 20 dB. — [DAFx archive](https://dafx.de/paper-archive/details/xRM0GiuF-JmeN0_aaP9VNg)
- **Esqueda et al. (2015), antialiased soft clipping with polynomial BLAMP, EUSIPCO 2015.** The soft clipper is split into a hard clip plus a low-order polynomial, with a BLAMP correction between them. — [PDF](https://new.eurasip.org/Proceedings/Eusipco/Eusipco2015/papers/1570104119.pdf)
- **Holters (2019), "Antiderivative Antialiasing for Stateful Systems", DAFx-19; extended in Applied Sciences 10(1):20 (2020).** The half-sample delay of ADAA breaks feedback loops. The fix fuses the antialiased nonlinearity with the integrator, which removes the extra delay. The journal version covers a wider class than single one-port nonlinearities (state-space circuits, first order). — [DAFx19 PDF](https://www.hsu-hh.de/ant/wp-content/uploads/sites/699/2020/10/DAFx2019_paper_4.pdf), [Appl. Sci. PDF](https://www.hsu-hh.de/ant/wp-content/uploads/sites/699/2020/10/applsci-10-00020-v2.pdf), [MDPI](https://mdpi.com/2076-3417/10/1/20)
- **Albertini, Bernardini, Sarti (2020), "Antiderivative Antialiasing in Nonlinear Wave Digital Filters", DAFx2020.** It gives arbitrary-order ADAA for WDF circuits with one nonlinear element, independent of the reference circuit. — [PDF](https://re.public.polimi.it/retrieve/e0c31c10-6d11-4599-e053-1705fe0aef77/DAFx2020_paper_35.pdf), [archive](https://dafx.de/paper-archive/details/1VN4BTM85kVIGKymyKzBXg)
- **Albertini, Bernardini, Sarti (2021), "Antiderivative Antialiasing Techniques in Nonlinear Wave Digital Structures", JAES 69(7/8):448-464.** It tests the method on diode clippers and a BJT circuit. — [AES e-library](https://aes2.org/publications/elibrary-page/?id=21115)
- **Werner (DAFx20in21), "An Equivalent Circuit Interpretation of Antiderivative Antialiasing".** It interprets ADAA for WDF capacitors and inductors. It credits Holters with first-order ADAA for state-space systems and Carson with the extension to second order. — [PDF](https://dafx2020.mdw.ac.at/proceedings/papers/DAFx20in21_paper_42.pdf)
- **La Pastina, D'Angelo (DAFx20in22), "Antiderivative Antialiasing with Frequency Compensation for Stateful Systems".** It notes that standard ADAA alters the frequency response of stateful systems and proposes compensation. — [PDF](https://dafx2020.mdw.ac.at/Proceedings/papers/DAFx20in22_paper_4.pdf)
- **La Pastina et al. (DAFx20in21), arbitrary-order IIR ADAA.** It notes that transcendental antiderivatives are costly and suggests lookup tables. — [PDF](https://dafx2020.mdw.ac.at/proceedings/papers/DAFx20in21_paper_27.pdf), [archive](https://dafx.de/paper-archive/details/85iuBri_h9LD-5i19PmqPQ)
- **Zheleznov, Bilbao (2024), "Interpolation Filters for Antiderivative Antialiasing", DAFx24.** For stateful systems, linear interpolation beat cubic in stability and simulation tests. — [PDF](https://dafx.de/paper-archive/2024/papers/DAFx24_paper_33.pdf)
- **Gabrielli, Squartini (2025), "Simplifying Antiderivative Antialiasing with Lookup Table Integration", DAFx25.** Antiderivatives are integrated numerically into lookup tables, so no closed form is needed. This suits our tabulated triode curves. — [archive](https://dafx.de/paper-archive/details/RwSEHYmiyYoDh3yJkkIiWw), [PDF](https://dafx25.dii.univpm.it/wp-content/uploads/2025/09/DAFx25_paper_30.pdf)
- **"Combined Derivative/Antiderivative Antialiasing" (DAFx).** It is listed in the archive; I did not read the details. — [archive](https://dafx.de/paper-archive/details/ipdAiRl7vCBKH-p3HY6_IQ)
- **Chowdhury, "Practical Considerations for Antiderivative Anti-Aliasing" (notebook/blog).** It covers ADAA1/2 definitions and implementation. — [ccrma](https://ccrma.stanford.edu/~jatin/Notebooks/adaa.html)
- **Diaz-Rohena (2023), "Improving saturators" (blog).** This practitioner post fixes the ill-conditioned branch (x[n] ≈ x[n-1]) threshold in ADAA, with a correction credited to Chowdhury. — [blog](https://josediazrohena.github.io/2023/05/01/57-improving-saturators.html)

### Inferences
- Our ADAA1 on static shapers is sound. ADAA in a feedback path (for example a grid-current or cathode loop) needs Holters' integrator fusion; otherwise the half-sample delay changes loop behaviour.
- Tabulated triode curves can carry tabulated antiderivatives (the Gabrielli and Squartini approach). This gives table-based ADAA, or ADAA2 using a second integral table, at near-zero extra cost.
- Combine ADAA with 2x oversampling, not with no oversampling: the ADAA droop then lies mostly above the audio band, and ADAA lets the oversampling factor drop.
- Watch the ill-conditioned branch threshold in float32 SIMD. Double precision or a relative-tolerance fallback is safer.

### Gaps
- I did not verify measured dB figures for ADAA1 vs ADAA2 vs oversampling on tube stages.

## Oversampling vs ADAA; resampler design

### Takeaway
Polyphase half-band IIR filters built from two allpass branches are the standard cheap choice (HIIR, Laurent de Soras), at the cost of nonlinear phase. The quasi-linear-phase variants and FIR filters cost more latency. A 2025 paper studies resampler design for multirate audio effects.

### Cited Findings
- Polyphase IIR half-band filters use two allpass branches, and MathWorks offers elliptic and quasi-linear-phase designs. — [MathWorks](https://www.mathworks.com/help/dsp/ref/dsp.iirhalfbandinterpolator-system-object.html)
- The Rust `halfband` crate's IIR mode is based on HIIR by Laurent de Soras. It lists phase-delay computation as a TODO, so it gives no latency figure. — [docs.rs](https://docs.rs/crate/halfband/0.2.0)
- Carson et al. (2025), "Resampling Filter Design for Multirate Neural Audio Effect Processing" (arXiv 2501.18470) compares resampling filters for audio effects. — [arXiv](https://arxiv.org/pdf/2501.18470)
- Oversampling does not remove intermodulation products that fall in-band, and 2x may not remove all aliasing. — [Sound On Sound](https://www.soundonsound.com/techniques/when-should-you-use-oversampling), [Sweetwater](https://www.sweetwater.com/insync/high-sampling-rates-sonic-benefit/)

### Inferences
- Our minimum-phase half-band IIR design matches common practice. Report its group delay at low frequencies to the host as latency, or accept it as part of the sound.
- Oversample once around the whole nonlinear preamp chain rather than per stage, to amortise the filter cost.

### Gaps
- No primary HIIR latency or attenuation tables were retrieved; see HIIR's own documentation (oversampling.txt).

## Perceptual thresholds and measurement

### Takeaway
I found no listening test for aliasing in distorted guitar amps. The closest evidence is a sawtooth audibility study (JASA 2012) and a MUSHRA test on neural distortion models, in which aliasing was not noticeable on real guitar and bass input.

### Cited Findings
- "Audibility of aliasing distortion in sawtooth signals..." (JASA 2012, PubMed 23039464) used 415-3951 Hz tones at 60 dB SPL, sampled at 44.1 kHz. Aliases above the fundamental needed up to 41 dB of attenuation to be inaudible (0, 19, 26, 27, 32 and 41 dB across the test frequencies). Aliases below the fundamental needed only 0-12 dB. The authors propose the A-weighted noise-to-mask ratio (NMR) as a metric. — [PubMed](https://www.pubmed.gov/23039464/)
- Carson, Wright, Bilbao (2025, arXiv 2505.11375) ran a MUSHRA test with 16 listeners on DI guitar, bass and sine sweeps. Aliasing from the original models was not noticeable on guitar and bass, and fine-tuned anti-aliased models kept their perceived quality. — [arXiv](https://arxiv.org/html/2505.11375v1)
- SNR of aliasing (harmonic vs non-harmonic energy) for a high-frequency sine is the standard objective metric in the BLAMP and ADAA papers. — [Esqueda TSP](https://www.pure.ed.ac.uk/ws/files/26997332/07499828.pdf), [Bilbao SPL](https://core.ac.uk/download/322479137.pdf)

### Inferences
- Test with a sine sweep from 1 to 10 kHz at high drive and plot the spectrogram. For a numerical figure, use a fixed high tone (for example 2-5 kHz), remove the harmonic bins and report alias SNR, plus A-weighted NMR. High-gain settings with a quiet input are the worst case.
- Real guitar signals mask aliasing well, so the oversampling factor could be set by drive level (for example 2x clean, 4-8x high gain).

### Gaps
- No guitar-amp-specific threshold study was found.

## Efficiency techniques and CPU budgets

### Takeaway
Use tables (with tabulated antiderivatives), polynomial BLAMP-style corrections, code generated without run-time abstraction, and SIMD across voices or channels. I found no published CPU numbers for commercial amp plugins.

### Cited Findings
- Chowdhury (2022), "chowdsp_wdf: An Advanced C++ Library for Wave Digital Circuit Modelling" (arXiv 2210.12554) covers compile-time and run-time APIs, explicit SIMD support and performance comparisons with other WDF libraries. — [arXiv](https://arxiv.org/pdf/2210.12554)
- Chowdhury, Rau (2026), "Performance-Oriented Wave Digital Circuit Emulation", DAFx26. Run-time abstraction and data layout add overhead, and generated code with minimal persistent state reaches near-ideal performance. — [PDF](https://www.dafx.de/paper-archive/2026/papers/DAFx26_paper_23.pdf)
- Lookup tables cut the cost of transcendental antiderivatives. — [La Pastina DAFx20in21](https://dafx2020.mdw.ac.at/proceedings/papers/DAFx20in21_paper_27.pdf), [Gabrielli 2025](https://dafx.de/paper-archive/details/RwSEHYmiyYoDh3yJkkIiWw)
- polyBLAMP is cheaper and lower-latency than oversampling. — [Esqueda TSP](https://www.pure.ed.ac.uk/ws/files/26997332/07499828.pdf)

### Inferences
- With AVX2, put 4 doubles or 8 floats across channels, unison stages or oversampled phases. Lay data out as a structure of arrays. Set FTZ/DAZ in the process call, and keep hysteresis in double precision only where it is needed.
- Warm-start Newton-Raphson from the previous sample; 1-3 iterations usually suffice when oversampled.

### Gaps
- I found no sourced figures for commercial plugin CPU budgets, Newton iteration counts, or K-method/multidimensional table benchmarks; Yeh's K-method and the Macak/Holters papers are worth fetching.
- Not fetched: Zavalishin, "The Art of VA Filter Design" (Native Instruments, free PDF), and KVR DSP forum threads.
