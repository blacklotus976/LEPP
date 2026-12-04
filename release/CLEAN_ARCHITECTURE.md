# Can the amp do clean? An analytical check (2026-12-02)

Measured on lepp_amp.dll: a 440 Hz sine, cabinet off, the CLEAN amp family; THD = total harmonic distortion.

## 1. The signal path is clean: yes
- With the amp stage off, the whole chain (oversampling, rate converters, EQ, output) gives **0.00% THD** at every level
  tested. The processing adds nothing.
- Oversampling, the rate converters and the generators at 192 kHz were checked earlier: no aliasing above −68 dB.

## 2. The amp can play clean: yes, at the low end of DRIVE
| DRIVE | input 0.1 | input 0.3 | dominant harmonic |
|---|---|---|---|
| 0.1 | 0.04% | 0.12% | 2nd (tube-like) |
| 0.3 | 0.13% | 0.40% | 2nd (tube-like) |
| 1.5 | 1.3% | 11% | **3rd** |

At low drive the amp is clean and its small distortion is 2nd-harmonic, as a real tube clean is. Distortion as a
pedal in front of a clean amp works: every drive pedal sits before the amp.

## 3. What the architecture gets wrong for real clean amps (why the AC30 and Deluxe lag)
1. **The Deluxe Reverb uses the wrong tone stack.** Its SUPER runs `tone_model = american`, which is the '59 Bassman
   (5F6-A) network. The Deluxe is an AB763 circuit: 250k treble, 250k bass, **no mid pot (a fixed 6.8k)**,
   100k slope resistor, 250 pF / 100 nF / 47 nF. *Fix: one new row in AmpStack.h (FmvStack::parts) plus `tone_model = deluxe`.
   Small.*
2. **The AC30's tone stack is an approximation.** The "vox" row is the Fender/Marshall network with one value pinned
   (marked "approximate: its R3 is fixed" in the code). The real Top Boost is a different circuit (treble and bass
   only, its own topology). *Fix: derive the Top Boost's own H(s) the way Yeh & Smith did for the Fender stack, then
   discretise it the same way. Medium: about a day.*
3. **A pushed clean distorts with the wrong harmonic.** The default preamp curve is a symmetric soft clip, so as soon
   as a clean amp is pushed (DRIVE about 1.5 and up) the 3rd harmonic wins. A real 12AX7 clean breaks up
   2nd-harmonic first (it is asymmetric). The Koren triode model exists (`tube_model = 0`) but isn't calibrated: it
   gives 14% THD at an input where the soft clip gives 1.3%. *Fix: calibrate the triode stage's gain and bias for the
   clean and crunch families, and make it their default. Medium.*
4. Not modelled, and fine for v1: the spring reverb and vibrato circuits (the captures are the normal channels without
   them); the Fender's lack of a cathode follower is already covered by the voicing.

## 4. Verdict
- **The architecture supports clean.** Nothing structural is missing; the chain is linear and the amp has a clean
  region with a tube-like harmonic signature.
- The clean SUPERs lag because of **two wrong or approximate tone stacks** and **an uncalibrated asymmetric preamp
  curve**. These are the three fixes above.
- **Plan (as agreed):** do the three fixes together once the architecture is finalised, then refit the clean-family
  SUPERs (Deluxe, AC30, Bassman 50, Bassman 5F6-A, JTM45) in one batch. Expected: AC30 about 6.2 → 5, Deluxe about
  5.6 → 4.5. These are estimates, not measured. The high-gain SUPERs don't depend on these parts and stay frozen.
