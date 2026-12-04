# Guitar cabinet modelling: speakers, enclosures, microphones, rooms

Scope note: this was a short research pass (about 10 tool calls). Several PDFs could not be machine-read (no PDF text tool), so some claims come from abstracts and search snippets. Items marked "UNVERIFIED (from memory)" were not confirmed in this session and must be checked before anyone relies on them.

## Measured guitar speaker responses, and how well a few biquads fit them

### Takeaway
The best-documented research case (a Celestion G12 Vintage 30 in an Engl 1x12) found the important effects are linear. A parallel second-order filter bank, with poles placed on a warped (roughly logarithmic) frequency scale, models them well. Published manufacturer charts give little numeric detail.

### Cited Findings
- Yeh, Bank and Karjalainen, "Nonlinear modeling of a guitar loudspeaker cabinet", DAFx-08, Espoo, 2008. They measured a Celestion G12 Vintage 30 in an Engl 12" cabinet. Their linear model is a parallel bank of second-order sections, with poles estimated by warped IIR design to get logarithmic frequency resolution. Their conclusion: "the most salient effects are linear", and the nonlinear effects are subtle. — [DAFx archive](https://dafx.de/paper-archive/details/AG5zvKHmRq14rK8R4Uyvew); [PDF](https://ccrma.stanford.edu/~dtyeh/cabinet08/dafx08cabinet.pdf); [sound examples](https://ccrma.stanford.edu/%7Edtyeh/cabinet08)
- Celestion's Vintage 30 datasheet gives only "Frequency range 70-5000 Hz" and "Sensitivity 100 dB". The response curve is published only as an image. — [Celestion V30](https://celestion.com/product/vintage-30/); [datasheet PDF](https://c3.zzounds.com/media/Vintage30-70c480f5fde7003e751aeabddc6b3ca9.pdf)
- One independent essay reports an anechoic 1 m on-axis V30 measurement with a +10 dB presence peak at 2.5 kHz and a steep roll-off above 5 kHz. This is a single, opinion-led source: low confidence. — [guitarcab essay](https://guitarcab.pages.dev/essays)
- A qualitative review (bonedo) says the V30 has harder highs and stronger mids than a Greenback or Blue. — [bonedo](https://www.bonedo.de/artikel/einzelansicht/celestion-vintage-30-test.html)
- Celestion's brochure covers the whole guitar range, including Greenback, G12T-75 and V30 curves (as images). — [Celestion Guitar Brochure 2024](https://celestion.com:443/wp-content/uploads/2024/01/Guitar_Brochure_2024.pdf)

### Inferences
- Our design (a 2nd-order high-pass, a few breakup peaks and a voice-coil roll-off) captures the broad shape. Yeh et al.'s approach suggests the 1-6 kHz breakup region needs many more resonances (dozens of parallel sections), with poles dense in log frequency, to sound "real". A handful of peaks will miss the jagged peak-and-notch fine structure that is a big part of each speaker's character.
- Concrete improvement: fit each of the 6 voicings offline to a measured or reference IR with Bank's parallel filter (warped poles, least-squares zeros). Ship the coefficients, and keep our parametric controls as modifiers on top.

### Gaps
- No numeric fitting error (dB versus filter order) was retrieved. Read Yeh 2008 and Bank's 2022 review for figures.
- No machine-readable measured curves were found for the Greenback, G12T-75, Jensen or EV speakers.
- Non-minimum-phase content (the deep notches from cone breakup and from the mic path) was not quantified in any source found.

## Nonlinear speaker behaviour at high level

### Takeaway
Nonlinearity (Bl(x), Kms(x), Le(x)) and thermal power compression are real. For guitar speakers they are secondary to linear colouration and mostly matter at low frequencies and high levels.

### Cited Findings
- Yeh et al. (2008) apply their nonlinearity only at low frequencies, where cone excursion is large, and describe the nonlinear effects as subtle. — [PDF](https://ccrma.stanford.edu/~dtyeh/cabinet08/dafx08cabinet.pdf)
- Schmitz and Embrechts (Univ. Liège) model a guitar loudspeaker with Volterra / nonlinear convolution kernels measured anechoically. They study how many kernels, and how long, are needed to cut CPU cost. — [ORBi](https://orbi.uliege.be/bitstream/2268/162510/1/Schmitz)
- Klippel's literature list includes "Perceptual and Physical Evaluation of Guitar Speakers" and "Prediction of Speaker Performance at High Amplitudes". Contents were not retrieved. — [Klippel papers](https://klippel.de/know-how/literature/papers/)
- Klippel states that voice-coil temperature (from dissipated power and ambient temperature) is the dominant cause of time-variant speaker behaviour. — [AES e-library](https://aes2.org/publications/elibrary-page/?id=13881) (snippet only)

### Inferences
- A cheap, plausible addition: a thermal power-compression state. Model Re(T) with a one- or two-time-constant thermal model driven by the signal's RMS. That gives a slow gain drop and a shift in Q at resonance. Add a mild excursion-dependent Kms(x)/Bl(x) softening on a low-passed path only.

### Gaps
- No listening-test data was found on whether speaker nonlinearity is audible for guitar. The Klippel guitar-speaker paper would be the source.

## Microphone modelling

### Takeaway
Practitioner sources agree that position (centre, dust-cap edge, cone), axis angle and distance drive the tone. No measured off-axis polar data for the SM57, MD421 or R121 was found in this pass.

### Cited Findings
- On-axis gives more treble and punch; off-axis is darker. Angle changes are especially strong with cardioid dynamics like the SM57. — [Sound On Sound, two-mic guitar tracking](https://www.soundonsound.com/techniques/two-mic-guitar-tracking); [Recording mag](https://www.recordingmag.com/resources/recording-info/mics-miking/capturing-the-cab/)
- The Fredman technique uses two SM57s (one on-axis, one about 45-55 degrees off-axis) with the capsules kept as close as possible to stay phase-aligned. — [Nail The Mix](https://nailthemix.com/fredrik-nordstroms-fredman-technique-for-guitars)
- Placement guide: centre versus cap edge versus cone comparison. — [Premier Guitar "Assume the Position"](https://www.premierguitar.com/articles/Assume_the_Position)

### Inferences
- Our piston directivity 2J1(x)/x term models the source. The mic also needs its own angle-dependent response: a polar pattern that varies with frequency, with a capsule high-frequency loss off-axis. Proximity gain should follow the polar type (zero for omni, about +6 dB/oct below the corner for figure-8 ribbons, less for cardioid). Inter-mic phase is already handled by geometry; add a polarity and time-align control.

### Gaps
- No measured polar or frequency-response data for the SM57, MD421, R121 or condensers. Manufacturer sheets give on-axis responses only.

## Enclosure acoustics and rooms

### Takeaway
Close-mic IRs sound boxy or fizzy partly because the close mic and its proximity effect colour the signal before any room is added. "Room-mic" captures of the speaker, cabinet and room together sound more natural than adding reverb afterwards.

### Cited Findings
- Adding reverb after a close-miked signal sounds like a recording played in a room, not a cab in a room. A room-mic capture includes speaker-cab-room interaction. — [Nail The Mix, room IRs](https://www.nailthemix.com/?p=15259)
- IRs are linear snapshots and cannot capture compression or distortion. — [Premier Guitar, Impulse Control](https://www.premierguitar.com/articles/20631-the-recording-guitarist-impulse-controlmastering-fake-spaces)
- Making cab IRs (Colin Cartmell interview). — [Sound On Sound](https://www.soundonsound.com/techniques/colin-cartmell-making-great-guitar-cab-irs)

### Inferences
- Our image-source early reflections are good. Add a diffuse late tail (a small FDN) and a separate "room mic" at 1-3 m, where the comb filtering from the cab's cones and the room averages out.

### Gaps
- No academic paper on panel resonances or 4x12 interference was retrieved in this pass.

## Commercial and research approaches; efficient IR approximation

### Takeaway
The commercial state of the art is dense multi-position IR capture with interpolation (Fractal DynaCab, Two Notes DynIR). The academic route to cheap approximation is Bank's warped or fixed-pole parallel filters.

### Cited Findings
- Two Notes DynIR: 8 mics per cabinet and "10K mic positions (front & back)", available only in Torpedo hardware and software. — [Two Notes DynIR](https://www.two-notes.com/dyn-ir)
- Fractal DynaCab Packs need Cab-Lab 4, which is free. It gives 360-degree mic placement and up to 4 IR slots. — [Cab-Lab 4](https://www.fractalaudio.com/cab-lab-4); [forum](https://forum.fractalaudio.com/threads/fractal-audio-dynacab-packs-now-available.198929)
- Bank's parallel filter method: design a warped IIR, take its poles and dewarp them; the warping parameter sets the frequency resolution; usually two warped-IIR designs are enough. — [Bank parfilt page](https://home.mit.bme.hu/~bank/parfilt)
- Bank, JAES 2022 review comparing warped, Kautz and fixed-pole parallel filters, with loudspeaker-room examples. — [doi:10.17743/jaes.2022.0016](https://doi.org/10.17743/jaes.2022.0016)
- Pakarinen and Yeh, "A Review on Digital Techniques for Modeling Vacuum-Tube Guitar Amplifiers", Computer Music Journal 33(2):85-100, 2009. Covers amplifier modelling and touches on the cabinet. — [Aalto](https://research.aalto.fi/en/publications/a-review-on-digital-techniques-for-modeling-vacuum-tube-guitar-am/); [PDF](https://www.effectrode.com/wp-content/uploads/2018/08/a_review_of_digital_techniques_for_modeling_guitar_amplifiers.pdf)

### Inferences
- For optional IR loading: a 2048-tap IR (about 43 ms at 48 kHz) costs little with uniformly partitioned FFT convolution, and non-uniform partitioning gives zero latency. An offline Bank parallel-filter fit (about 30-60 second-order sections) can turn user IRs into a cheap, interpolable model. UNVERIFIED (from memory): the cost figures are general knowledge, not taken from a source.

### Gaps
- Not found in this pass: Kemp, "effects of speaker cabinet"; Rämö / Välimäki cabinet papers; Line 6 Helix cab internals; Neural DSP's methods. Kemp may refer to Michael Kemp's (Sintefex) AES work on convolution / dynamic convolution. UNVERIFIED (from memory).
- Kautz-filter guitar-cab specifics were not retrieved.
