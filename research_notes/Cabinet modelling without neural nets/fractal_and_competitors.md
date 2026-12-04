# Fractal Audio and competitors: non-neural amp and cabinet modelling

Researched 2026-11-26. Most claims about methods come from vendor pages and forum posts, and are marked as such. The Fractal wiki (wiki.fractalaudio.com/wiki) returned HTTP 403 and was not bypassed. No Neural DSP or Positive Grid cab documentation was found in this pass.

## Fractal Audio: company, philosophy, generations, MIMIC

### Takeaway
Fractal (founder Cliff Chase, New Hampshire) presents itself as doing circuit-level, physics-based modelling, improved over named generations: MIMIC (2013), Cygnus (2021), CNFB (2022), Cygnus X-3 (2024). The public detail comes mainly from release notes and Chase's forum posts. There is no full technical paper.

### Cited Findings
- Chase interviews (2011) cover Fractal's "quality first" approach and its modelling of tube and solid-state power amps — [Guitar Messenger](https://guitarmessenger.com/?p=10622); [Musicgearsource 2011](https://musicgearsource1.blogspot.com/2011/11/interview-cliff-chase-from-fractal.html)
- Fractal's own timeline: MIMIC first appeared in Axe-Fx II firmware 10 (April 2013); Cygnus reached the Axe-Fx III in April 2021 and the FM3 in June 2021; the "Chase Nonlinear Feedback" (CNFB) method was announced in January 2022; Cygnus X-3 is dated August 2024 — [Fractal About](https://www.fractalaudio.com/about)
- MIMIC is not a real-time process. It is an offline method: Fractal measures the real amp and corrects the model where the two differ — [Fractal forum, V10 MIMIC whitepaper thread](https://forum.fractalaudio.com/threads/v10-mimic-whitepaper.66887/)
- Cygnus extends "SpectrumTrack" and pays particular attention to amps with cascaded gain stages and to how palm-muted chugs feel — [MusicRadar FM9](https://www.musicradar.com/news/fractal-audio-fm9-amp-modeller-fx&quot); [Fractal About](https://www.fractalaudio.com/about)
- The amp model's voicing changes with the speaker impedance curve. Each model's default curve matches the speaker most often paired with the real amp. Users can scale the curve's DC resistance (DCR) to match a measured cab, for example 14.5/14.0 = 1.036 — [forum post](https://forum.fractalaudio.com/goto/post?id=2701904); [Impedance curves thread](https://forum.fractalaudio.com/threads/impedance-curves-are-my-new-go-to-for-tone-shaping.182195/post-2237264); [Impedance curve editor thread](https://forum.fractalaudio.com/threads/speaker-impedance-curve-editor.193372/)

### Inferences
- Fractal's model is "white-box" circuit simulation plus measurement-driven correction (MIMIC). This is the closest commercial precedent for a purely mathematical amp. On the cab side, though, Fractal relies on measured IRs (next section).
- The speaker impedance curve feeding back into the power amp is a fully physical element, and users value it. A physical product should copy it.

### Gaps
- No primary technical paper on the G3, G4 or Cygnus internals was found. "G3/G4" naming was not verified in this pass.
- The Fractal wiki was blocked (403), so wiki parameter definitions were not read.

## Fractal cabinets: Cab-Lab, DynaCab, UltraRes, speaker nonlinearity

### Takeaway
Fractal's cabs are a hybrid. The linear part is measured IRs: UltraRes, and DynaCab "3D" capture sets with 360-degree placement and variable distance. The nonlinear and interactive parts are parametric: the impedance curve, Speaker Drive, Speaker Compression, Thump, Proximity and Air.

### Cited Findings
- Cab-Lab 4 is free (v1.01.01, 11 Dec 2025, per the listing). DynaCab places virtual mics on a virtual speaker in real time, built from a "3D" set of captures with several microphones, 360-degree placement and variable distances. Fractal claims more resolution than its hardware — [Cab-Lab 4 page](https://www.fractalaudio.com/cab-lab-4); [KVR](https://www.kvraudio.com/product/cab-lab-4-by-fractal-audio-systems)
- Paid DynaCab packs (vintage 4x12, York Audio Recto 4x12, AC20 1x12 and others) allow up to four DynaCab selections or mics per mix. A forum answer says the packs work only in Cab-Lab and are exported as user IRs for hardware (unverified) — [Shop: Wave One](https://shop.fractalaudio.com/cab-packs-wave-one-package-deal); [Shop: York Recto](https://shop.fractalaudio.com/dynacab-pack-york-audio-4x12-recto); [Forum](https://forum.fractalaudio.com/threads/what-is-the-difference-between-dyna-cab-and-standard-ir.193431)
- A Fractal-affiliated forum post claims "thousands of IRs per cab" and many tens of thousands in total. The exact count per cab and the interpolation method are not published (unverified) — [Cab-Lab 4 release thread](https://forum.fractalaudio.com/goto/post?id=2471902)
- The FM3 supports UltraRes IRs (forum) — [Forum](https://forum.fractalaudio.com/threads/what-is-the-difference-between-dyna-cab-and-standard-ir.193431)
- Speaker Drive models magnetic compression, which is really distortion caused by nonlinear cone excursion against applied voltage. Per a community source, the default of 2.0 gives roughly 1 dB of compression — [Forum](https://forum.fractalaudio.com/goto/post?id=2276767); [Blocks Guide PDF](https://www.fractalaudio.com/downloads/manuals/fas-guides/Fractal-Audio-Blocks-Guide.pdf)
- Thump (the older "Thunk") simulates very-low-frequency interaction between the cab and the guitar. Higher values mean the guitar is closer to the cab — [Axe-Fx II quick reference](https://manualmachine.com/fractal/axefxii/21326058-quick-reference-manual)
- Proximity adds mic proximity-effect bass. Air mixes in a low-pass-filtered direct signal to reduce "boxiness" — [Forum](https://forum.fractalaudio.com/goto/post?id=2129600); [Gen1 wiki Cab](https://wiki.fractalaudio.com/gen1/index.php?title=Cab)
- One user reports that some Speaker Drive and Thump combinations make notes drop out (unconfirmed bug report) — [Forum](https://forum.fractalaudio.com/goto/post?id=2286930)

### Inferences
- What users praise in Fractal cabs is realism from real measurements, plus "feel" from parametric speaker nonlinearity and impedance interaction. The parametric layer is exactly the part a mathematical product can match or beat.

### Gaps
- The DynaCab mic list, distance range, angle steps, interpolation, and UltraRes length or sample rate were not confirmed (the manual and wiki were not read).
- No independent review (SOS, Premier Guitar) of DynaCab was found.

## Competitors' cab approaches

### Takeaway
Every major competitor uses measured IRs underneath. Some, like Two Notes DynIR and IK VIR, use dense capture grids. Others, like Line 6 (since 3.50), use a small set with parametric distance and early reflections. Kemper adds coarse parametric shaping (High/Low Shift, Character).

### Cited Findings
- **Two Notes DynIR**: each cabinet has 8 mics and several rooms, and Two Notes cites "10K mic positions (front & back)". Hardware such as Captor X and CAB M+ allows 2 mics per cab. GENOME allows 2 cabs with 4 mics in total — [Two Notes DynIR](https://www.two-notes.com/dyn-ir); [Gearnews NAMM 2022](https://www.gearnews.com/namm-2022-two-notes-genome-dynirs-and-studio-fx-for-guitar-and-bass)
- Criticism of Two Notes: some packs support only 1 mic on Captor X, and the sales pages did not say so — [Rig-Talk](https://www.rig-talk.com/forum/threads/captor-x-dynirs-some-cabs-only-support-1-mic-vs-2-mics.262288/)
- **Line 6 Helix 3.50** (Nov 2022) was billed as the "biggest sonic improvement". It brought new cabs with mic angle 0 or 45 degrees, position Center to Cap Edge to Edge, distance 1 to 12 inches in 1/4-inch steps, dual cabs with pan and delay, and 66 to 88% less DSP. Helix Stadium drops the old Hybrid cabs — [Line 6 release notes](https://kb.line6.com/helix-3-50-release-notes); [Gearnews](https://www.gearnews.com/line-6-helix-firmware-update-3-50-massive-overhaul-to-cab-engine); [Stadium manual](https://manuals.line6.com/en/helix-stadium/rev-b-v1.2/cab-blocks)
- On the older Helix cabs, forum posters say the stock cabs are IRs with parametric controls on top. One user's pink-noise measurement found that more distance gives a 6 to 12 dB low roll-off, and that early reflections give a small 300 to 500 Hz bump. Users criticised the lack of off-axis control — [Line 6 forum 21656](https://line6.com/support/topic/21656-irs-versus-helix-cab-sims/); [35760](https://line6.com/support/topic/35760-assorted-helix-miccab-trivia/)
- **Kemper**: the cab section has High Shift, Low Shift and Character, plus newer per-rig Low and High Cut. Users lower High Shift (for example to -0.7) to tame brittle highs. Kemper's Kone speaker is a full-range driver that plays "speaker imprints" of real speakers — [Kemper forum 61826](https://forum.kemper-amps.com/forum/thread/61826-who-uses-the-high-shift-and-pure-cabinet); [34356](https://forum.kemper-amps.com/forum/thread/34356-cab-high-shift); [Kemper imprints](https://www.kemper-amps.com/speaker-imprints)
- **IK AmpliTube 5 VIR**: 600 IRs per speaker (2,400 for a 4x12), with a grid for snapping to captured points or blending between them. In 2019 IK admitted the 3D Cab Room may have offered "too much flexibility" — [Rekkerd](https://rekkerd.org/out/ik-multimedia-amplitube5); [KVR thread](https://www.kvraudio.com/forum/viewtopic.php?p=7486974)
- **ToneX**: captures can have their amp and cab parts swapped in TONEX — [KVR](https://www.kvraudio.com/forum/viewtopic.php?p=7487534)
- **Fully modelled (non-IR) cabs exist only in niche plugins**: Muramasa Electrum (16 cabs and 21 character variants, apparently modelled); Melda MCabinet (resonator-based, SOS judged it "convincing" and easy to tweak); Celestion SpeakerMix Pro models power handling — [SOS Electrum](https://www.soundonsound.com/reviews/muramasa-audio-electrum); [SOS MCabinet](https://www.soundonsound.com/reviews/melda-production-mcabinet); [SOS SpeakerMix Pro](https://www.soundonsound.com/reviews/celestion-speakermix-pro)

### Inferences
- The industry uses IRs because a linear speaker, mic and room response is captured exactly by measurement and cheaply by convolution. Modelling cone breakup, cab resonances and mic polar patterns from first principles is hard, and listeners judge cabs against real mic recordings. No flagship hardware product ships a fully physical cab.
- Recommendation: being purely mathematical sells well for the amp, as Fractal's circuit-modelling reputation shows, and for the nonlinear and interactive parts of the speaker. A purely mathematical linear cab response is a risk, because reviewers compare it with IR realism. A competitive hybrid would be:
  1. a physical amp with an impedance-curve load
  2. a physical nonlinear speaker stage: excursion distortion, thermal compression, thump/proximity
  3. a linear stage that is either a parametric or physical resonator model (mathematical purity) or user IR loading (realism), with a DynaCab-style placement UI and interpolation between positions.

  Marketing could then say "no neural nets, no captured amp" while still accepting IRs.

### Gaps
- No primary documentation was found for the Neural DSP cab section (mic choice and position per plugin, IR loader) or the Positive Grid BIAS cab system.
- No definition of Kemper's "Character" was found. The manual was not read.
- No blind-test data comparing physical and IR cabs was found.
