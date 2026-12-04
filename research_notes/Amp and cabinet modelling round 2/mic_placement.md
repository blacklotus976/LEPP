# Guitar Cabinet Microphone Placement and Microphone Responses (for a physical cab simulator)

Note: about 13 tool calls were used. Published *numeric* plots of mic position on guitar speakers are scarce online. Most hard numbers below come from Alex Case (AES), manufacturer spec sheets, Recording Hacks, and textbook piston theory. Anything marked **[EST]** is a derived or textbook estimate, not a measurement found in a source.

## 1. Spectrum vs position across the speaker (cap centre, cap edge, cone, cone edge)

### Takeaway
Moving off-centre mainly removes and roughens the highs. Alex Case's AES measurements show notches of 4 to 14 dB starting as low as about 2 kHz once the mic is about 1 inch off-centre. The response also shifts as the speaker goes into breakup. The lows and lower mids (below about 1 kHz) barely change with lateral position at a fixed close distance.

### Cited Findings
- Moving the mic off-centre reduces the highs, and more so further out: 4 to 14 dB down at frequencies as low as 2 kHz. Moving from centre toward the edge makes the high end roll off and become "choppy" (irregular) — [Alex Case, "Recording Electric Guitar: the Science and the Myth" (JAES 2010, Scribd copy)](https://es.scribd.com/document/299455209/Alex-Case-Recording-Electric-Guitar-the-Science-and-the-Myth); [AES e-lib 15244](https://secure.aes.org/forum/pubs/journal/?elib=15244)
- The peaks and valleys move as the speaker enters breakup, so the response depends on level — Case (as summarised in search of the same source above). Verify against the AES original.
- Qualitative consensus: dust cap is brightest, and the sound darkens toward the surround — [Premier Guitar](https://www.premierguitar.com/the-recording-guitarist-mic-makes-right); [Harmony Central](https://www.harmonycentral.com/articles/guitar-amp-miking-101); [Thomann online expert](https://www.thomannmusic.com/onlineexpert_page_recording_e_guitars_microphone_positioning.html)
- Speaker character is set mostly by breakup above about 500 Hz. At a few kHz, roughly 1-inch patches of a 12-inch cone move independently. The guitar band is about 70 Hz to 6 kHz. Typical resonance (fs) is 50 to 150 Hz. Sensitivity is 95 to 100 dB at 1 W/1 m. 16 ohm versions are slightly brighter than 8 ohm. SOS's test positions were 0.5 inch on centre, 7 inches on centre, 0.5 inch at the cone edge, 1 inch at 45 degrees off-centre, and a room ribbon at about 8 ft — [Sound On Sound, Understanding & recording guitar speakers](https://www.soundonsound.com/techniques/understanding-recording-guitar-speakers)
- Forum rule of thumb (anecdotal): a typical guitar speaker has an 8 to 12 dB peak at 2 to 3 kHz and rolls off at about 24 dB/oct above 3 to 4 kHz — [diyAudio post](https://www.diyaudio.com/community/goto/post?id=5392477)

### Inferences
- Model suggestion **[EST]**: treat the cone as a set of radiating zones (cap/dome, inner cone, outer cone, surround). Each zone has its own high-frequency transfer function. A close mic sums these zones with path delays from the mic to each zone. Off-centre positions then naturally give comb-like notches at 2 to 8 kHz of the size Case measured (4 to 14 dB). That is probably more physical than a single low-pass.
- The dust cap acts as a small, stiff dome. Its radius is about 2 to 2.5 cm on a 12-inch speaker **[EST]**. It radiates up to about 5 to 8 kHz with wide dispersion. That explains the "fizz" at cap centre.
- Guitar speakers have no phase plug. The "phase plug effect" in guitar-mic folklore actually refers to the dust cap or dome radiator **[EST]**.

### Gaps
- I found no published Celestion, Jensen, OwnHammer, York Audio or Two Notes plots with dB values per position in text form. Celestion's datasheets give only on-axis 1 W/1 m curves. Case's full figures need the AES paper.

## 2. Distance (grille to 1 m+) and angle (0 to 90 degrees)

### Takeaway
Distance mainly changes the bass, through proximity effect on directional mics, and adds room/floor comb filtering. Angle mainly lowers the top end, through cone directivity plus the mic's own off-axis response.

### Cited Findings
- Backing the mic away reduces the lows more than the highs, because proximity effect drops off. Distance also adds comb filtering from reflections in the mids and highs — [Case](https://es.scribd.com/document/299455209/Alex-Case-Recording-Electric-Guitar-the-Science-and-the-Myth)
- A 45-degree angle gives a darker, bassier sound than on-axis — [Recording Magazine](https://www.recordingmag.com/resources/recording-info/mics-miking/capturing-the-cab/). Fredman technique: two SM57s, one at about 0 degrees and one at about 45 to 55 degrees, both aimed at the cone centre — [Nail The Mix](https://www.nailthemix.com/?p=10171)
- Aiken measured a late-70s Marshall 4x12 (G12M-25 Greenbacks) with an SM57 at 45 degrees on the lower-left speaker, using an HP 3580A analyser. The curve exists only as an image — [Aiken Amps](https://aikenamps.com/index.php/frequency-response-of-a-marshall-4x12-cabinet)
- Piston directivity: D(theta) = 2 J1(ka sin theta)/(ka sin theta). Near-omni when ka < 1; side lobes appear as ka grows — [Penn State, Russell demo](https://www.acs.psu.edu/drussell/demos/baffledpiston/baffledpiston.html); [arXiv 2108.04660](https://arxiv.org/pdf/2108.04660)
- Above ka of about 2, the direct radiator concentrates output on axis — [Acoustics: Sound Fields (O'Reilly)](https://www.oreilly.com/library/view/acoustics-sound-fields/9780128152287/XHTML/B9780128152270000066/sec-s0160.xhtml). Real cones are not rigid pistons, so the model fails above breakup — [Aarts (Philips) paper](https://nuhagphp.univie.ac.at/janssen/data/p203.pdf)

### Inferences
- For a 12-inch speaker, the effective piston radius a is about 0.13 m, so ka = 1 at about 420 Hz and ka = 2 at about 840 Hz. At ka = 3 (about 1.26 kHz), the -3 dB half-angle is about 30 degrees, and at ka = 6 (about 2.5 kHz) it is about 15 degrees **[EST, computed from the formula]**.
- Breakup makes the radiating area shrink toward the centre at high frequency. The effective radius falls, so a real cone beams *less* than a rigid piston above about 2 kHz but is peakier **[EST]**. Simulator model: use a frequency-dependent effective radius a(f) that shrinks above about 1.5 kHz.
- Near field: the far-field directivity applies only beyond about r > a^2/lambda (about 0.2 m at 4 kHz for a = 0.13 m) **[EST]**. Inside that distance, a close mic hears the local zone. That is why lateral position matters more than angle at 1 inch.
- Proximity effect, point source at distance r, first-order mic with pattern A + B cos(theta) (omni A=1, B=0; cardioid 0.5/0.5; hypercardioid 0.25/0.75; figure-8 0/1). The on-axis gain relative to far field is |A + B(1 + 1/(jkr))| / (A + B) **[standard textbook derivation, EST — not found in a source here]**.
  - Figure-8 boost is about 20log10 sqrt(1+(kr)^-2). At 5 cm and 100 Hz (kr about 0.092), that is about +21 dB. This matches SOS's ">20 dB at 100 Hz at 5 cm" — [SOS proximity effect](https://www.soundonsound.com/techniques/proximity-effect)
  - Cardioid gives about half the gradient share — [Schoeps](https://schoeps.de/en/knowledge/knowledge-base/technical-basics/proximity-effect.html); [SOS](https://www.soundonsound.com/techniques/proximity-effect). Omni has none. Practical boosts are up to about 16 dB, mostly below 100 Hz — [Sweetwater](https://www.sweetwater.com/insync/proximity-effect/)
  - A speaker cone is not a point source. Up close, the effective r is about the cone radius, so the boost saturates at the grille **[EST]**.
  - Source level does not change proximity effect; only distance and frequency do — [SOS](https://www.soundonsound.com/techniques/proximity-effect)

### Gaps
- No measured angle sweep (0/15/30/45/60/90 degrees) with dB values for a guitar speaker was found.

## 3. Measured responses and polar data of common guitar mics

### Takeaway
Spec sheets give shapes, not numbers in text. Recording Hacks has the best numeric reading for the e906.

### Cited Findings
- SM57: cardioid, 40 Hz to 15 kHz, 1.9 mV/Pa. Contoured presence rise (the commonly read value from the chart is about +5 to +6 dB at about 5 to 6 kHz **[EST from chart, not text]**). The grille adds a boost above 5 kHz. The transformerless mod extends the lows and lowers output by about 10 dB — [Recording Hacks SM57](https://recordinghacks.com/microphones/Shure/SM57); [Shure SM57 manual](https://manualslib.fr/manual/342718/Shure-Sm57.html)
- e906: supercardioid, 40 Hz to 18 kHz, 2.2 mV/Pa, presence filter centred at 4.2 kHz — [Sennheiser spec](https://sennheiser.com/globalassets/digizuite/41690-en-e_906_product_specification_v1.1_en.pdf). Measured: LF rolloff about 120 Hz, flat to 2.5 kHz, then +5 dB at about 4.2 kHz (flat setting), +7 dB (boost), +2 dB (cut) — [Recording Hacks e906](https://recordinghacks.com/microphones/sennheiser/e906)
- MD421-II: cardioid, 30 Hz to 17 kHz, with a 5-position bass roll-off switch — [Sennheiser spec](https://www.sennheiser.com/globalassets/digizuite/41804-en-sp_1314_v1.0_md_421-ii_product_specification_en.pdf)
- Royer R-121: figure-8 ribbon, 30 Hz to 15 kHz ±3 dB. The back side is slightly brighter within about 3 ft. Proximity effect is gentle — [Royer cutsheet](https://media.sweetwater.com/store/media/r121_R-121cutsheet.pdf); [R-121 manual](https://www.fullcompass.com/common/files/1782-R121Manual.pdf)

### Inferences
- Figure-8 ribbons have a true null at 90 degrees and identical polarity-inverted rear lobes. Simulate an R-121 as a B = 1 gradient mic with a gentle high-frequency rolloff above about 10 kHz **[EST]**.
- Off-axis of SM57-class dynamics: highs fall off progressively, with roughly -3 to -6 dB at 5 to 8 kHz by 45 degrees **[EST from typical polar charts; not verified numerically]**.

### Gaps
- No text-numeric polar data was found for the U87, C414, M160 or SM57 off-axis. The PDFs hold images only, so digitising the plots would be needed.

## 4. Multi-mic phase, rooms, floor, 4x12 specifics

### Takeaway
Path difference sets the comb: notches at f = (2n+1)/(2 dt), with dt = dd/343 m/s. Alignment is done mechanically (AxeMount) or by sliding or delaying tracks in the DAW.

### Cited Findings
- The Royer AxeMount aligns the SM57 and R-121 capsules physically — [Production Expert](https://www.production-expert.com/production-expert-1/2020/1/28/royer-labs-axemount-is-the-key-to-in-phase-multi-mic-guitar-recording-we-show-you-how?format=amp)
- Fully time-aligning a room mic can make the instrument sound less "upfront" — [SOS node](https://www.soundonsound.com/node/4922985); Radial Phazer/PhazeQ give continuous phase shift — [Musician's Friend](https://musiciansfriend.com/pro-audio/radial-engineering-phazer-active-class-a-analogue-phase-controller)
- Floor reflection creates a comb filter. Changing the mic height by a few inches changes the sound dramatically. Raising the cab removes floor coupling of the lows and reduces the comb filtering, but can lose low end. Carpet reduces brightness — [SOS](https://www.soundonsound.com/node/4904550); [Sweetwater](https://www.sweetwater.com/insync/what-is-it-comb-filtering/); [Mogami](https://mogamicable.com/2024/?p=172)
- A 4x12 baffle is "more hole than wood" and is braced to the back panel. Removing the bracing reduces low end — [SOS](https://www.soundonsound.com/techniques/understanding-recording-guitar-speakers)

### Inferences
- 1 ms corresponds to about 34 cm. A 2.5 cm offset between capsules gives a first notch at about 6.9 kHz **[EST, calculated]**.
- Floor bounce: for a mic at height h and a source at height hs, horizontal distance d, the reflected path is sqrt(d^2 + (h+hs)^2). For a mic at 1 m with both heights at 0.4 m, the extra path is about 0.28 m, giving a first notch at about 610 Hz **[EST]**. A cab sitting on the floor is a half-space source (+3 to +6 dB at low frequency) **[EST, standard boundary theory]**.
- Closed-back 4x12 internal volume is about 100 to 120 L for 4 drivers. Typical system resonance is about 80 to 110 Hz, giving the familiar ~100 Hz "thump" **[EST; no measured source found]**. For a non-miked speaker, a close mic picks it up at about -15 to -25 dB, delayed by its distance (about 35 cm apart) **[EST]**.

### Gaps
- No measured closed-back 4x12 impedance or resonance curve was found in text. Aiken's curve exists only as an image. Two Notes, OwnHammer and Fractal Cab-Lab docs were not reached within the call budget.
